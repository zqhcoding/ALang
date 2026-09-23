import pty
import os
import fs
import time

# BUG: lost stdin wakeup under the parallel M:N runtime (default settings).
#
# A coroutine parked on readRaw(1) inside a pty can miss its wakeup when the
# parked reader re-parks frequently while bytes keep arriving. The parked
# coroutine stays CORO_WAITING forever, the event loop itself stays alive
# (timer/signal waiters keep cycling), and the process hangs even after EOF
# (0x04) is written. Reproduction rate without any special env: roughly 2
# hangs in 8 full runs of the drive sequence below (one pty child per
# iteration). Amplifier: run with AL_CO_SCHED_STRESS=on to widen the race
# windows - the same sequence then hangs far more often.
#
# Observed (AL_CORO_TRACE=1 on the hung child): the reader coroutine's last
# event is a scheduler slice-out (SUSPENDED) followed by a channel-send
# park; no re-enqueue ever follows, all workers sit idle on the scheduler
# cv, while a second coroutine's 1s signal-wait loop keeps running,
# proving the event loop pumps normally.
#
# Expected: every byte written to the pty (including the final 0x04 EOF)
# wakes the parked reader; the child exits with code 0 within the deadline
# on every iteration.
#
# Run: output/bin/al tests/coroutine/test_co_mn_stdin_lost_wakeup.al
#      (optionally AL_CO_SCHED_STRESS=on for a faster repro)

function fail(msg) {
    <: "FAIL: " + msg
    exit(1)
}
function expect(cond, msg) {
    if not cond {
        fail(msg)
    }
}

alBinary = os.getEnv("AL_TEST_BIN")
if alBinary == void || alBinary.len == 0 {
    fail("AL_TEST_BIN env not set (tests/run.sh must set AL_TEST_BIN)")
}

iters = os.getEnv("REPRO_ITERS", "6")

# The victim: a raw-mode process with the same coroutine shape as a TUI app
# under the default parallel runtime - one coroutine parked on stdin
# (readRaw(1) re-parks on every burst byte), one signal waiter cycling with
# a 1s timeout (keeps the event loop visibly alive in the trace), and the
# main coroutine sleeping in a bounded loop (frame-ticker stand-in).
childScript = "import os\n"
childScript = childScript + "import time\n"
childScript = childScript + "import signal\n"
childScript = childScript + "\n"
childScript = childScript + "st = {\"run\": true}\n"
childScript = childScript + "evCh = channel(64)\n"
childScript = childScript + "\n"
childScript = childScript + "# Reader: parks on stdin, does per-byte work and posts to the bus\n"
childScript = childScript + "# (lexer/dispatcher stand-in), then re-parks for the next byte.\n"
childScript = childScript + "function InputCo() {\n"
childScript = childScript + "    setRawMode(true)\n"
childScript = childScript + "    <: \"READY\\n\"\n"
childScript = childScript + "    acc = \"\"\n"
childScript = childScript + "    while st[\"run\"] {\n"
childScript = childScript + "        b = readRaw(1)\n"
childScript = childScript + "        if b == void {\n"
childScript = childScript + "            st[\"run\"] = false\n"
childScript = childScript + "            <: \"EOF\\n\"\n"
childScript = childScript + "            exit(0)\n"
childScript = childScript + "        }\n"
childScript = childScript + "        acc = acc + str(ord(b)) + \",\"\n"
childScript = childScript + "        if acc.len > 64 { acc = \"\" }\n"
childScript = childScript + "        evCh.send(\"key\")\n"
childScript = childScript + "    }\n"
childScript = childScript + "}\n"
childScript = childScript + "\n"
childScript = childScript + "function ResizeCo() {\n"
childScript = childScript + "    while st[\"run\"] {\n"
childScript = childScript + "        signal.waitSignal(\"SIGWINCH\", 1000)\n"
childScript = childScript + "    }\n"
childScript = childScript + "}\n"
childScript = childScript + "\n"
childScript = childScript + "# Frame loop stand-in: drains the bus and builds a full-screen grid\n"
childScript = childScript + "# per frame (rendering-like CPU + GC pressure at ~30fps).\n"
childScript = childScript + "function MainCo() {\n"
childScript = childScript + "    while st[\"run\"] {\n"
childScript = childScript + "        r = evCh.tryRecv()\n"
childScript = childScript + "        while r[1] {\n"
childScript = childScript + "            r = evCh.tryRecv()\n"
childScript = childScript + "        }\n"
childScript = childScript + "        lines = []\n"
childScript = childScript + "        i = 0\n"
childScript = childScript + "        while i < 24 {\n"
childScript = childScript + "            lines.append(\"x\" * 80)\n"
childScript = childScript + "            i += 1\n"
childScript = childScript + "        }\n"
childScript = childScript + "        s = \"\\n\".join(lines)\n"
childScript = childScript + "        <: s\n"
childScript = childScript + "        time.sleep(0.03)\n"
childScript = childScript + "    }\n"
childScript = childScript + "}\n"
childScript = childScript + "\n"
childScript = childScript + "co InputCo()\n"
childScript = childScript + "co ResizeCo()\n"
childScript = childScript + "co MainCo()\n"
childScript = childScript + "while st[\"run\"] {\n"
childScript = childScript + "    time.sleep(0.02)\n"
childScript = childScript + "}\n"

childPath = "/tmp/_al_stdin_lost_wakeup_child.al"
fs.writeFile(childPath, childScript)

tracePath = "/tmp/_al_stdin_lost_wakeup_child_trace.txt"

# Drain whatever the pty has buffered without waiting.
function drain(p) {
    return p.read(4096)
}

hangs = 0
i = 0
while i < iters {
    # stderr goes to a file so an AL_COROTRACE run stays inspectable
    # post-mortem without interleaving with the pty stream.
    p = pty.spawn(["sh", "-c", "exec " + alBinary + " " + childPath + " 2>" + tracePath], 24, 80)

    started = false
    deadline = time.timeMs() + 3000
    while time.timeMs() < deadline {
        chunk = drain(p)
        if chunk.contains("READY") {
            started = true
            break
        }
        if not p.poll() {
            break
        }
        time.sleep(0.01)
    }
    if not started {
        p.kill()
        p.close()
        fail("iteration " + str(i) + ": child never reached READY")
    }

    # Burst phase: frequent byte arrivals force park -> unblock -> re-park
    # cycles on the reader, which is where the wakeup goes missing.
    j = 0
    while j < 5 {
        p.write("a")
        time.sleep(0.05)
        drain(p)
        j += 1
    }
    j = 0
    while j < 5 {
        p.write("b")
        time.sleep(0.05)
        drain(p)
        j += 1
    }
    j = 0
    while j < 50 {
        p.write("c")
        time.sleep(0.04)
        j += 1
    }
    deadline = time.timeMs() + 500
    while time.timeMs() < deadline {
        drain(p)
    }

    # EOF must quit the child cleanly.
    p.write(chr(4))
    exited = false
    deadline = time.timeMs() + 10000
    while time.timeMs() < deadline {
        if not p.poll() {
            exited = true
            break
        }
        drain(p)
        time.sleep(0.01)
    }
    if not exited {
        hangs += 1
        tail = fs.readFile(tracePath)
        <: "HANG on iteration " + str(i) + " (child trace tail):"
        <: tail
        p.kill()
        p.close()
        fail("iteration " + str(i) + ": child hung after EOF (" + str(hangs) + " hang(s) so far)")
    }
    code = p.wait()
    p.close()
    expect(code == 0, "iteration " + str(i) + ": child exit code " + str(code) + ", expected 0")
    i += 1
}

if hangs > 0 {
    fail(str(hangs) + " hang(s) observed")
}
<: "PASS: " + str(iters) + " pty children all exited on EOF under the parallel runtime"
