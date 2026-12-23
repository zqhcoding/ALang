#!al
# Guard: al verify drives a virtual clock, deterministic single executor and
# host-injected random seed. Two runs with the same advance sequence must
# produce identical timing and random values, and virtual sleep must not wait
# real time.
import os
import sys
import fs
import path

function SysExec() {
    return sys.executable
}

function EntryDir() {
    return path.dirName(sys.argv[0])
}

if sys.platform == "windows" {
    print("SKIP cli verify deterministic on Windows")
} else {
    bin = SysExec()
    dir = EntryDir()
    scratch = os.mkTmpDir()
    child = dir + "/verify_child_clock.al"
    out1 = scratch + "/r1.txt"
    out2 = scratch + "/r2.txt"

    function Run(outPath) {
        return "rm -f \"" + outPath + ".ready\"; (while [ ! -f \"" + outPath +
               ".ready\" ]; do sleep 0.05; done; printf '{\"id\":1,\"cmd\":\"advanceTime\",\"ms\":10000}\\n') | \"" +
               bin + "\" verify --verify-seed=7 --verify-epoch-ms=1700000000000 --control=stdio \"" + child +
               "\" \"" + outPath + "\" >/dev/null 2>&1"
    }

    started = os.system(Run(out1))
    ended = os.system(Run(out2))
    assert(started == 0, "first deterministic run failed: " + str(started))
    assert(ended == 0, "second deterministic run failed: " + str(ended))

    r1 = fs.readFile(out1)
    r2 = fs.readFile(out2)
    assert(r1 == r2, "two identical verification runs diverged: " + r1 + " vs " + r2)
    parts = r1.split(":")
    assert(parts[0] == "0", "virtual monotonic clock must start at 0, got " + parts[0])
    assert(parts[1] == "10000", "advanceTime(10000) must wake sleep(10), got " + parts[1])
    assert(parts[2] == "1700000010000", "virtual wall clock must follow advance, got " + parts[2])

    # No real 10-second sleep: the shell pipeline only sleeps 0.2s. Measure a
    # single run through the parent's real clock as a coarse guard.
    import time
    startMs = time.monotonicMs()
    rc = os.system(Run(out1))
    elapsed = time.monotonicMs() - startMs
    assert(rc == 0, "third deterministic run failed")
    assert(elapsed < 5000, "virtual sleep consumed real time: " + str(elapsed) + "ms")
    print("PASS cli verify deterministic")
}
