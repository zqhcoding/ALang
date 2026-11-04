# Wait-point count-pairing storm guard: many SHORT registered native-wait
# brackets (BeginNativeWait/EndNativeWait around a 2ms stall) collide their
# End path with in-flight GC collection rounds while the main coroutine
# churns allocations to keep rounds firing back-to-back. The End path must
# release its waitPointCount_ registration exactly once per bracket
# regardless of any round in flight: a leak here inflated the barrier
# predicate every round (firing rounds with unparked mutators mutating the
# heap - the slab ledger corruption flood) and finally pinned
# safepointCount_ + waitPointCount_ past totalWorkers_ so the quorum could
# never hold again (the permanent barrier behind the heartbeat-stall
# watchdog aborts).
#
# Child envs (this test's .env):
#   AL_CO_MAXPROCS=4            - M:N with 3 pthread workers + main
#   AL_VM_WATCHDOG_TIMEOUT=2    - fast escalation on any quorum stall
#   AL_GC_THRESHOLD=200         - aggressive round cadence (back-to-back
#                                 collections racing the End path)
#   AL_VM_STRAGGLER_SIM_MS=2    - short registered brackets
#   AL_VM_STRAGGLER_SIM_WAIT=1  - route the stall through the real
#                                 wait-point protocol (Begin/End)
#   AL_VM_STRAGGLER_SIM_COUNT=3000 - storm: thousands of brackets spread
#                                 across the workers' loop tops
# The child must finish cleanly: no watchdog dump, no barrier stall.

import os
import sys
import fs

if sys.platform == "windows" {
    <: "SKIP: the storm rides the POSIX watchdog escalation path; keep one\n"
       "canonical platform for now.\n"
    exit(0)
}

# Churn budget adapts to the round mode: stress scheduling collapses slices
# ~100x, so the full budget would blow the stress round's per-test timeout;
# the reduced count still spans the 6s of storm brackets many times over.
churnN = 12000000
if os.getEnv("AL_CO_SCHED_STRESS") == "on" {
    churnN = 300000
}

childLines = [
    "#!al",
    "# Wait-point storm child: allocation churn on main requests back-to-back",
    "# GC rounds while the workers' loop tops fire thousands of short",
    "# registered native-wait brackets. Expected: every round completes, the",
    "# process survives, the barrier counts stay balanced.",
    "",
    "buf = []",
    "i = 0",
    "while i < " + str(churnN) + " {",
    "    buf.append(%\"storm-{i}\")",
    "    if buf.len > 3000 {",
    "        buf = []",
    "    }",
    "    i += 1",
    "}",
    "<: \"STORM-DONE wait-point-pairing\""
]

tmpBase = os.getEnv("TMPDIR")
if tmpBase == void || tmpBase == "" {
    tmpBase = os.getEnv("TEMP")
}
if tmpBase == void || tmpBase == "" {
    tmpBase = "/tmp"
}
childPath = tmpBase + "/al_wait_point_storm_child.al"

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

out = os.popen("cd " + tmpBase + " && " + sys.executable + " " + childPath + " 2>&1", "r")

assert(out.find("STORM-DONE") >= 0, "child did not survive the bracket storm:\n" + out)
dumpLeft = false
if fs.exists(dumpDir) {
    for e : fs.scanDir(dumpDir) {
        if e["name"].startsWith("al_watchdog_dump_") {
            dumpLeft = true
        }
    }
}
assert(!dumpLeft, "watchdog aborted during the bracket storm:\n" + out)

fs.removeFile(childPath)

<: "PASS test_co_safepoint_wait_point_storm"
