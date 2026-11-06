#!al
# Guard (island report channel): the AL_GC_STATS report token writes one
# [GCISLAND] line per reclaimed island into the resolved dump directory -
# the observation channel that makes the cycle collector's verdicts
# readable in the field. The parent points AL_CRASH_DUMP_DIR at a fresh
# directory so the assertion reads exactly this run's artifact, spawns the
# child with the production collector pinned, and expects the report file
# to appear inside it - which also exercises the directory-creation side
# of the dump-dir resolution contract.
import os
import sys
import time
import fs

childMode = os.getEnv("AL_ISLAND_REPORT_CHILD", "") == "1"

if childMode {
    # The collector mode, the stats tokens and the threshold are all read
    # once at process start - the parent sets them before spawning, which is
    # the only way they can take effect here.
    function MakeIsland() {
        a = {}
        b = {}
        a["peer"] = b
        b["peer"] = a
    }
    MakeIsland()
    # Settle window with settling churn: rounds fire on the allocation
    # threshold, so a pure sleep would never hand the island to a verdict.
    s = 0
    while s < 20 {
        junk = []
        i = 0
        while i < 200 {
            junk.append("settle-" + str(i))
            i += 1
        }
        time.sleep(0.2)
        s += 1
    }
    print("PASS gc/island-report\n")
} else {
    os.setEnv("AL_ISLAND_REPORT_CHILD", "1")
    # The mode/token/threshold pins MUST land in the child's environment
    # before spawn: they are read once at process start and an in-script
    # os.setEnv cannot affect them.
    os.setEnv("AL_GC_MODE", "cycle")
    os.setEnv("AL_GC_STATS", "1,report")
    os.setEnv("AL_GC_THRESHOLD", "1000")
    dumpDir = "/tmp/gc_island_report_" + str(time.monotonicMs())
    os.setEnv("AL_CRASH_DUMP_DIR", dumpDir)
    cmd = %"{sys.executable} {sys.argv[0]} 2>&1"
    text = os.popen(cmd, "r")
    assert(text.contains("PASS gc/island-report"), %"child did not pass:\n{text}")
    reportPath = dumpDir + "/alang_gc_islands.log"
    report = ""
    try {
        report = fs.readFile(reportPath)
    } catch e {
        # The assertion below names the missing artifact.
    }
    assert(report.contains("[GCISLAND]"),
        %"island report missing at {reportPath}; child output:\n{text}")
    assert(report.contains("members="), "island report line carries the member count")
    print("island report guard complete")
}
