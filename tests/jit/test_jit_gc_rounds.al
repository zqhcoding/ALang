#!al
# GC rounds must still run while a JIT-covered hot loop executes.
#
# The trace loop-tick (compiled into every traced back-edge, default on)
# consumes pending GC safepoints; the historical concern was that a JIT loop
# with no side exits could starve GC rounds entirely. This test spawns a child
# `al` process with AL_GC_THRESHOLD=1 (collect on nearly every allocation) and
# AL_GC_STATS=1, runs an allocation-heavy hot loop in the child, and asserts
# the child completed AND at least one GC round ran. This is the observation
# counterpart of reviews/issues/issue_235 (zero-round trace loops with zero
# allocations); the allocation-heavy shape must always round.
#
# POSIX-only harness: spawns the child via `sh -c '... ; echo EXIT=$?'` with
# env vars as shell prefix. The GC behavior itself is platform-independent;
# on Windows the runtime path is covered by the gc/mem_suite instead.
import os
import sys
import fs

if sys.platform == "windows" {
  <: "SKIP (POSIX-only): test_jit_gc_rounds"
} else {

# Locate the al binary relative to this script (tests/jit/<name>.al).
script = sys.argv[0]
root = script.replace("/tests/jit/test_jit_gc_rounds.al", "")
alBin = root + "/output/bin/al"

# Child script: hot loop allocating a fresh dict per outer iteration with a
# short inner build/read loop (the dict_get_set shape, sized for a fast run).
childScript = "/tmp/al_test_jit_gc_rounds_child_" + str(os.pid()) + ".al"
childCode = "i = 0 : int\nsum = 0 : int\nwhile i < 200000 {\n  d = {}\n  j = 0 : int\n  while j < 10 {\n    d[j] = j * 2\n    j = j + 1\n  }\n  sum = sum + d[5]\n  i = i + 1\n}\n<: \"sum=\" + str(sum)\n"
fs.writeFile(childScript, childCode)

outFile = "/tmp/al_test_jit_gc_rounds_out_" + str(os.pid()) + ".txt"
cmd = "sh -c 'AL_GC_THRESHOLD=1 AL_GC_STATS=1 " + alBin + " " + childScript + " > " + outFile + " 2>&1; echo EXIT=$?'"
exitLine = os.popen(cmd)
assert(exitLine.startsWith("EXIT=0"), "child must exit 0, got: " + exitLine)

out = fs.readFile(outFile)
assert(out.contains("sum=2000000"), "child loop result must be exact (200000 * 10)")

gcRounds = 0
for line : out.split("\n") {
  if line.contains("[GCROUND]") {
    gcRounds = gcRounds + 1
  }
}
assert(gcRounds >= 1, "at least one GC round must run during the JIT-covered loop, got: " + str(gcRounds))

fs.removeFile(childScript)
fs.removeFile(outFile)

<: "PASS: test_jit_gc_rounds (rounds=" + str(gcRounds) + ")"

}
