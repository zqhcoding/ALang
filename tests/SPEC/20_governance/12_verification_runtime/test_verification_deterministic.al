#!al
# al verify drives a virtual clock through the local control channel: the
# same advance sequence wakes the same waits in the same order, virtual
# sleep consumes no real time, and the host seed makes math.random stable.
import os
import sys
import fs
import time
import gov_util

if sys.platform == "windows" {
  <: "SKIP: verification deterministic on Windows"
} else {
  bin = gov_util.SysExec()
  dir = gov_util.EntryDir()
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
  assert(started == 0, "first verification run failed: " + str(started))
  assert(ended == 0, "second verification run failed: " + str(ended))

  r1 = fs.readFile(out1)
  r2 = fs.readFile(out2)
  assert(r1 == r2, "identical verification runs must agree: " + r1 + " vs " + r2)
  parts = r1.split(":")
  assert(parts[0] == "0", "virtual monotonic clock starts at 0, got " + parts[0])
  assert(parts[1] == "10000", "advanceTime(10000) must wake sleep(10), got " + parts[1])
  assert(parts[2] == "1700000010000", "virtual wall clock must follow the advance, got " + parts[2])

  startMs = time.monotonicMs()
  rc = os.system(Run(out1))
  elapsed = time.monotonicMs() - startMs
  assert(rc == 0, "third verification run failed")
  assert(elapsed < 5000, "virtual sleep consumed real time: " + str(elapsed) + "ms")

  fs.removeTree(scratch)
  <: "PASS: verification deterministic"
}
