#!al
# SPEC 14.3 / SPEC 14.8: stdin blocking semantics under coroutines.
#
# Guards two documented claims:
#   1. A coroutine executing a stdin read (readLine/readRaw/input/>:) with an
#      empty input queue parks itself in CORO_WAITING (".state == \"waiting\"")
#      and registers a stdin watcher -- it is NOT "suspended".
#   2. Main-coroutine stdin blocking is cooperative: the event loop keeps
#      pumping and sibling coroutines keep scheduling while the main coroutine
#      waits; the line is delivered by the watcher and the read retries from
#      the rewound pc.
#
# Determinism: each child script runs under a fresh pty whose master is held
# open with no data written, so the read stays parked in "waiting" (a /dev/null
# stdin would deliver EOF and complete the read). The child reports its
# observation on stdout; the parent asserts on the collected output.
import pty
import os
import fs
import time
import sys

function isWindows() {
    return os.uname()["sysname"] == "Windows"
}

alBinary = os.getEnv("AL_TEST_BIN")
if alBinary == void || alBinary.len == 0 {
    # Fallback for direct tests/SPEC/run.sh invocation: derive the repo root
    # from this script's own absolute path (argv[0] is the script path).
    marker = "/tests/SPEC/"
    pos = sys.argv[0].rfind(marker)
    if pos > 0 {
        alBinary = sys.argv[0][0:pos] + "/output/bin/al"
    }
}
assert(alBinary != void && alBinary.len > 0, "cannot locate al binary (AL_TEST_BIN unset)")
assert(fs.exists(alBinary), "al binary not found at: " + alBinary)

tmpDir = os.getEnv("TMPDIR")
if tmpDir == void || tmpDir.len == 0 {
    tmpDir = os.getEnv("TEMP")
}
if tmpDir == void || tmpDir.len == 0 {
    tmpDir = "/tmp"
}

function waitFor(p, marker, timeoutMs) {
    buf = ""
    deadline = time.timeMs() + timeoutMs
    while time.timeMs() < deadline {
        buf = buf + p.read(50)
        if buf.find(marker) >= 0 {
            return buf
        }
    }
    return buf
}

# --- Scenario 1: reader coroutine parked on stdin is in "waiting" state ---
childA = tmpDir + "/_al_coro_stdin_state_child.al"
scriptA = "#!al\n"
scriptA = scriptA + "function Reader() {\n"
scriptA = scriptA + "    x = readLine()\n"
scriptA = scriptA + "    return x\n"
scriptA = scriptA + "}\n"
scriptA = scriptA + "c = co Reader()\n"
scriptA = scriptA + "yield\n"
scriptA = scriptA + "import os\n"
scriptA = scriptA + "envProcs = os.getEnv(\"AL_CO_MAXPROCS\")\n"
scriptA = scriptA + "parallelMode = envProcs != \"\" && envProcs != \"0\" && envProcs != \"1\"\n"
scriptA = scriptA + "sawWaiting = false\n"
scriptA = scriptA + "state = c.state\n"
scriptA = scriptA + "if parallelMode {\n"
scriptA = scriptA + "    # Parallel scheduling may still be running the reader; poll for the\n"
scriptA = scriptA + "    # parked state instead of observing one instant.\n"
scriptA = scriptA + "    for i : range(200) {\n"
scriptA = scriptA + "        if c.state == \"waiting\" {\n"
scriptA = scriptA + "            sawWaiting = true\n"
scriptA = scriptA + "            break\n"
scriptA = scriptA + "        }\n"
scriptA = scriptA + "        state = c.state\n"
scriptA = scriptA + "    }\n"
scriptA = scriptA + "} else {\n"
scriptA = scriptA + "    sawWaiting = (state == \"waiting\")\n"
scriptA = scriptA + "}\n"
scriptA = scriptA + "if sawWaiting {\n"
scriptA = scriptA + "    <: \"WAITING-OK\"\n"
scriptA = scriptA + "} else {\n"
scriptA = scriptA + "    <: \"BAD-STATE:\" + state\n"
scriptA = scriptA + "}\n"
fs.writeFile(childA, scriptA)

# The child runs under the legacy single-worker runtime regardless of the
# parent's AL_CO_MAXPROCS: the stdin parking-state semantics this scenario
# checks are a cooperative-scheduling property (parallel mode restricts
# worker-coroutine stdin reads by design, SPEC 14.14).
pa = pty.spawn(["/bin/sh", "-c", "unset AL_CO_MAXPROCS; exec \"$0\" \"$@\"", alBinary, childA], 24, 80)
bufA = waitFor(pa, "STATE", 5000)
assert(bufA.find("WAITING-OK") >= 0, "reader coroutine should report waiting while parked on stdin, output: " + bufA)
assert(bufA.find("BAD-STATE") < 0, "unexpected state reported: " + bufA)
pa.close()

# --- Scenario 2: main coroutine blocks cooperatively on stdin while sibling coroutines keep scheduling ---
childB = tmpDir + "/_al_coro_stdin_main_block_child.al"
scriptB = "#!al\n"
scriptB = scriptB + "import time\n"
scriptB = scriptB + "progress = 0\n"
scriptB = scriptB + "function Ticker() {\n"
scriptB = scriptB + "    extern progress\n"
scriptB = scriptB + "    for i : range(200) {\n"
scriptB = scriptB + "        progress = progress + 1\n"
scriptB = scriptB + "        time.sleep(0.001)\n"
scriptB = scriptB + "    }\n"
scriptB = scriptB + "}\n"
scriptB = scriptB + "t = co Ticker()\n"
scriptB = scriptB + "line = readLine()\n"
scriptB = scriptB + "if line.contains(\"ping\") {\n"
scriptB = scriptB + "    if progress >= 50 {\n"
scriptB = scriptB + "        <: \"MAIN-BLOCK-OK progress=\" + str(progress)\n"
scriptB = scriptB + "    } else {\n"
scriptB = scriptB + "        <: \"BAD-PROGRESS:\" + str(progress)\n"
scriptB = scriptB + "    }\n"
scriptB = scriptB + "} else {\n"
scriptB = scriptB + "    <: \"BAD-LINE:\" + str(line)\n"
scriptB = scriptB + "}\n"
fs.writeFile(childB, scriptB)

pb = pty.spawn(["/bin/sh", "-c", "unset AL_CO_MAXPROCS; exec \"$0\" \"$@\"", alBinary, childB], 24, 80)
time.sleep(0.4)
pb.write("ping\n")
bufB = waitFor(pb, "BLOCK", 5000)
assert(bufB.find("MAIN-BLOCK-OK") >= 0, "main readLine should unblock via stdin watcher with siblings scheduling, output: " + bufB)
assert(bufB.find("BAD-") < 0, "unexpected child report: " + bufB)
pb.close()

fs.removeFile(childA)
fs.removeFile(childB)

<: "PASS: coroutine stdin waiting state guards"
