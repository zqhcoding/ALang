#!al
# Safepoint-barrier straggler watchdog guard: a worker stalled inside a long
# native call (past every safepoint arrival point, immune to SIGURG) must
# never wedge the process silently - the watchdog dump has to name the
# barrier shape ("GC safepoint barrier straggler: quorum X/Y ...") and carry
# every worker's native stack so the straggler's call site is identifiable.
#
# The child runs under three pinned envs, scoped to the CHILD COMMAND ONLY:
#   AL_CO_MAXPROCS=4            - M:N with 3 pthread workers + main
#   AL_VM_WATCHDOG_TIMEOUT=2    - fast escalation
#   AL_VM_STRAGGLER_SIM_MS=9000 - test injection: one worker sleeps inside
#                                 the worker-loop body (past the barrier
#                                 arrival point) for 9s
# The envs ride the command line, NOT this test's own environment: the
# straggler sim and the fast watchdog apply process-wide, so a .env file
# (or an inherited export) would also arm THIS driver - its own exit-time
# GC round would then face the sleeping worker and the 2s watchdog would
# abort the driver right after it printed PASS. The child-only scoping
# keeps the driver on the default 30s watchdog with no simulated
# straggler; the command-line assignments also override any round envs
# the suite wraps this test in, so the child stays deterministic.
# The main coroutine churns allocations, requests a GC barrier and parks at
# the barrier; the simulating worker never arrives. The watchdog escalates
# (2s timeout + 4 SIGURG preempt rounds) and aborts with the dump.
#
# This driver asserts on the dump file (written to the shared crash-dump dir):
#   - the refined "GC safepoint barrier straggler" reason with the quorum
#     counts, not the generic heartbeat-stall wording
#   - a "=== Worker Thread Native Stacks ===" section with captured frames
#     (empty before the fix: the section filtered on the std::thread
#     fallback container, which is empty on the primary pthread path)

import os
import sys
import fs

runPrefix = void
runPrefix = void

if sys.platform == "windows" {
    <: "SKIP: worker stack capture rides on POSIX signals (SIGUSR1)\n"
    exit(0)
}

childLines = [
    "#!al",
    "# Safepoint-barrier straggler child: allocation churn on the main",
    "# coroutine requests GC barriers; the injected straggler worker never",
    "# arrives. The watchdog dump+abort is the expected outcome.",
    "",
    "buf = []",
    "i = 0",
    "while i < 30000000 {",
    "    buf.append(%\"item-{i}\")",
    "    if buf.len > 5000 {",
    "        buf = []",
    "    }",
    "    i += 1",
    "}",
    "<: \"CHILD-DONE (unexpected - watchdog should have aborted first)\""
]

tmpBase = os.getEnv("TMPDIR")
if tmpBase == void || tmpBase == "" {
    tmpBase = os.getEnv("TEMP")
}
if tmpBase == void || tmpBase == "" {
    tmpBase = "/tmp"
}
childPath = tmpBase + "/al_safepoint_straggler_child.al"

# Watchdog dumps land in the shared crash-dump dir (out of the working tree,
# PID-suffixed): AL_CRASH_DUMP_DIR verbatim, else <tmp>/alang_crash.
dumpDir = os.getEnv("AL_CRASH_DUMP_DIR")
if dumpDir == void || dumpDir == "" {
    dumpDir = tmpBase + "/alang_crash"
}

# Pre-clean stale watchdog dumps so the post-run scan names THIS run's file.
if fs.exists(dumpDir) {
    for e : fs.scanDir(dumpDir) {
        if e["name"].startsWith("al_watchdog_dump_") {
            fs.removeFile(dumpDir + "/" + e["name"])
        }
    }
}
fs.writeFile(childPath, childLines.join("\n") + "\n")

runPrefix = ""
if sys.platform == "windows" {
    runPrefix = "cd /d " + tmpBase + " && "
} else {
    runPrefix = "cd " + tmpBase + " && "
}
# Child-only env assignments (see the header comment): MAXPROCS pins the
# quorum shape (4 workers), the 2s watchdog escalates fast, the 9s sim makes
# one worker a barrier straggler, and AL_CO_MN=2 forces the eager pool so
# the worker loop (and the sim) exist from the start.
childEnv = "AL_CO_MAXPROCS=4 AL_VM_WATCHDOG_TIMEOUT=2 AL_VM_STRAGGLER_SIM_MS=9000 AL_CO_MN=2"
out = os.popen(runPrefix + childEnv + " '" + sys.executable + "' '" + childPath + "' 2>&1", "r")

assert(out.find("CHILD-DONE") < 0, "child finished normally - watchdog did not fire:\n" + out)

dumpName = ""
for e : fs.scanDir(dumpDir) {
    if e["name"].startsWith("al_watchdog_dump_") {
        dumpName = e["name"]
    }
}
assert(dumpName != "", "no watchdog dump written to " + dumpDir + ":\n" + out)
dumpPath = dumpDir + "/" + dumpName

dump = fs.readFile(dumpPath)
assert(dump.find("GC safepoint barrier straggler: quorum ") >= 0,
       "dump does not name the barrier-straggler shape:\n" + dump)
assert(dump.find("=== Worker Thread Native Stacks ===") >= 0,
       "dump missing the worker native stacks section:\n" + dump)
assert(dump.find("-- worker 1 --") >= 0, "dump missing worker 1 stack:\n" + dump)
stackSection = dump.slice(dump.find("=== Worker Thread Native Stacks ==="))
assert(stackSection.find("MnWorkerLoop") >= 0 || stackSection.find("0x") >= 0,
       "worker stacks captured no frames:\n" + stackSection)

fs.removeFile(dumpPath)
fs.removeFile(childPath)

<: "PASS test_co_safepoint_straggler_watchdog"
