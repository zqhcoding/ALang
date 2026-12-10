#!al
# Native wait-point survival guard: a worker stalled INSIDE a registered
# native wait (BeginNativeWait/EndNativeWait around a pure blocking syscall)
# counts as quiescent for the GC safepoint quorum, so rounds requested during
# the stall complete and the process lives. Contrast with
# test_co_safepoint_straggler_watchdog (bare-sleep stall): the identical
# churn storm there aborts with a watchdog dump within seconds - this one
# must finish cleanly.
#
# Child envs (this test's .env):
#   AL_CO_MAXPROCS=4            - M:N with 3 pthread workers + main
#   AL_VM_WATCHDOG_TIMEOUT=2    - fast escalation (would abort within ~6s)
#   AL_VM_STRAGGLER_SIM_MS=9000 - stall duration
#   AL_VM_STRAGGLER_SIM_WAIT=1  - route the stall through the real wait-point
#                                 protocol instead of a bare sleep
# The main coroutine churns allocations forcing barrier rounds DURING the 9s
# registered stall; every round must complete (the wait-point worker is
# counted as arrived-equivalent). A quorum stall here would watchdog-abort
# and leave a dump file - both fail the assertions. The churn size (12M)
# is a harness budget: ~2 minutes under the ASan forensic baseline, well
# inside the suite timeout, and still spans the stall many times over.

import os
import sys
import fs

runPrefix = void
runPrefix = void

if sys.platform == "windows" {
    <: "SKIP: the injection hook and the stall shape are platform-neutral, but\n"
       "the POSIX watchdog escalation path (SIGURG rounds) is what the\n"
       "contrast guard exercises; keep one canonical platform for now.\n"
    exit(0)
}

# Churn budget adapts to the round mode: stress scheduling collapses slices
# ~100x, so the full budget would blow the stress round's per-test timeout;
# a reduced count still spans the 9s stall many times over there.
churnN = 12000000
if os.getEnv("AL_CO_SCHED_STRESS") == "on" {
    churnN = 300000
}

childLines = [
    "#!al",
    "# Wait-point survival child: allocation churn on the main coroutine",
    "# requests GC barrier rounds while one worker sits inside a registered",
    "# native wait. Expected: every round completes, the process survives.",
    "",
    "buf = []",
    "i = 0",
    "while i < " + str(churnN) + " {",
    "    buf.append(%\"item-{i}\")",
    "    if buf.len > 5000 {",
    "        buf = []",
    "    }",
    "    i += 1",
    "}",
    "<: \"CHILD-DONE wait-point-survival\""
]

tmpBase = os.getEnv("TMPDIR")
if tmpBase == void || tmpBase == "" {
    tmpBase = os.getEnv("TEMP")
}
if tmpBase == void || tmpBase == "" {
    tmpBase = "/tmp"
}
childPath = tmpBase + "/al_wait_point_survival_child.al"

# Watchdog dumps land in the shared crash-dump dir (out of the working tree,
# PID-suffixed): AL_CRASH_DUMP_DIR verbatim, else <tmp>/alang_crash. Pre-clean
# stale dumps so the post-run scan proves THIS child never aborted.
dumpDir = os.getEnv("AL_CRASH_DUMP_DIR")
if dumpDir == void || dumpDir == "" {
    dumpDir = tmpBase + "/alang_crash"
}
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
out = os.popen(runPrefix + sys.executable + " " + childPath + " 2>&1", "r")

assert(out.find("CHILD-DONE") >= 0, "child did not survive the registered stall:\n" + out)
assert(out.find("barrier straggler") < 0, "wait-point member was treated as a straggler:\n" + out)
dumpLeft = false
if fs.exists(dumpDir) {
    for e : fs.scanDir(dumpDir) {
        if e["name"].startsWith("al_watchdog_dump_") {
            dumpLeft = true
        }
    }
}
assert(!dumpLeft, "watchdog aborted despite the registered wait point:\n" + out)

fs.removeFile(childPath)

<: "PASS test_co_safepoint_wait_point_survives"
