#!al
# Guard: virtual time controls wall and monotonic time queries plus sleep.
import os
import sys
import path
import fs
import time

function SysExec() { return sys.executable }
function EntryDir() { return path.dirName(sys.argv[0]) }

if sys.platform == "windows" {
    print("SKIP time virtual clock on Windows")
} else {
    bin = SysExec()
    dir = EntryDir()
    scratch = os.mkTmpDir()
    child = dir + "/verify_time_child.al"
    out = scratch + "/r.txt"
    cmd = "rm -f \"" + out + ".ready\"; (while [ ! -f \"" + out +
          ".ready\" ]; do sleep 0.05; done; printf '{\"id\":1,\"cmd\":\"advanceTime\",\"ms\":5000}\\n') | \"" + bin +
          "\" verify --verify-epoch-ms=1000000 --control=stdio \"" + child + "\" \"" + out + "\" >/dev/null 2>&1"
    realStart = time.monotonicMs()
    rc = os.system(cmd)
    realElapsed = time.monotonicMs() - realStart
    assert(rc == 0, "virtual time child failed: " + str(rc))
    assert(realElapsed < 5000, "virtual sleep took real time: " + str(realElapsed))
    parts = fs.readFile(out).split(":")
    assert(parts[0] == "1000000", "initial virtual wall clock mismatch: " + parts[0])
    assert(parts[1] == "1005000", "virtual wall clock did not advance: " + parts[1])
    assert(parts[2] == "0", "virtual monotonic start mismatch: " + parts[2])
    assert(parts[3] == "5000", "virtual sleep did not use advance: " + parts[3])
    print("PASS time virtual clock")
}
