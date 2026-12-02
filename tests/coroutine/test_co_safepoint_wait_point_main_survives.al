#!al
# Main-thread wait-point survival guard: the VM MAIN thread parked inside a
# registered native wait (BeginNativeWait/EndNativeWait bracket) must hold
# the watchdog heartbeat-stall escalation. A registered wait is a
# quiescence contract - the thread executes no bytecode and mutates no heap
# while parked (the GC quorum counts it as arrived-equivalent) - and any
# blocking module call may legitimately outlive the base budget (a modal
# dialog, a slow device, a subprocess). The VM thread is also the platform
# pump on the GUI medium, so aborting here killed real applications whose
# only fault was a blocking native call running longer than the budget.
#
# The child parks the main coroutine in os.popen for the full sleep (the
# adapter brackets popen+drain+pclose in the wait-point protocol) under a
# short watchdog budget. Expected: the residence notice is logged, the
# process survives, and no watchdog dump appears. Contrast: before the
# hold, the heartbeat-stall escalation fired preempt rounds the parked
# thread can never reach and aborted with a dump ~2 budgets in.

import os
import sys
import fs

if sys.platform == "windows" {
    <: "SKIP: the POSIX watchdog escalation path (SIGURG rounds) is the\n"
       "canonical contrast; keep one platform for now.\n"
    exit(0)
}

childLines = [
    "#!al",
    "# Parks the MAIN coroutine inside the registered native wait for the",
    "# full subprocess lifetime, then reports survival.",
    "import os",
    "r = os.popen(\"sleep 8\", \"r\")",
    "<: \"CHILD-DONE main-wait-point\""
]

tmpBase = os.getEnv("TMPDIR")
if tmpBase == void || tmpBase == "" {
    tmpBase = os.getEnv("TEMP")
}
if tmpBase == void || tmpBase == "" {
    tmpBase = "/tmp"
}
childPath = tmpBase + "/al_wait_point_main_child.al"

# A dedicated dump dir for this run: pre-clean, then the post-run scan
# proves THIS child never aborted.
dumpDir = tmpBase + "/al_wait_point_main_dumps"
if fs.exists(dumpDir) {
    for e : fs.scanDir(dumpDir) {
        fs.removeFile(dumpDir + "/" + e["name"])
    }
    fs.removeDir(dumpDir)
}
fs.mkDir(dumpDir)

fs.writeFile(childPath, childLines.join("\n") + "\n")

# Short watchdog budget (3s) against the 8s registered wait: the old
# escalation aborted the child ~2 budgets in; the hold must carry it the
# full 8s. The residence notice rides stderr (2>&1).
cmd = "cd " + tmpBase + " && AL_VM_WATCHDOG_TIMEOUT=3 AL_CRASH_DUMP_DIR=" + dumpDir +
    " AL_VM_MAIN_STALL_SIM_MS=8000 AL_VM_MAIN_STALL_SIM_WAIT=1 " +
    sys.executable + " " + childPath + " 2>&1"
out = os.popen(cmd, "r")

assert(out.find("CHILD-DONE main-wait-point") >= 0,
    "child did not survive the registered main-thread wait:\n" + out)
assert(out.find("Hang Detected") < 0 && out.find("SIGABRT") < 0,
    "watchdog aborted a registered main-thread wait:\n" + out)
assert(out.find("escalation held") >= 0,
    "residence notice for the held escalation missing:\n" + out)
dumpLeft = false
if fs.exists(dumpDir) {
    for e : fs.scanDir(dumpDir) {
        if e["name"].startsWith("al_watchdog_dump_") {
            dumpLeft = true
        }
    }
}
assert(!dumpLeft, "watchdog dump left behind:\n" + out)

fs.removeFile(childPath)
for e : fs.scanDir(dumpDir) {
    fs.removeFile(dumpDir + "/" + e["name"])
}
fs.removeDir(dumpDir)

<: "PASS test_co_safepoint_wait_point_main_survives"
