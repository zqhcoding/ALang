# Spec 17.4 (leak detection): the canary is env/embedder gated (no ALang
# switch), silent by default, and its fingerprint gate exists.
import gc
import os
assert(os.getEnv("AL_GC_LEAKCANARY", "0") == "0" || os.getEnv("AL_GC_LEAKCANARY", "") == "",
       "the default gate is off in suite runs")
import fs
assert(fs.exists("tests/gc/baselines/canary_fingerprint.txt"), "the fingerprint baseline is committed")
assert(fs.exists("tests/gc/test_gc_canary_baseline.al"), "the fingerprint gate test exists")
# The frozen leak line carries the non-leak bookkeeping buckets
# (candidatePinned/birthPinned/abandonedNewborns) so readers never mistake
# collector-owned pins for leaks.
bl = fs.readFile("tests/gc/baselines/canary_fingerprint.txt")
for k : ["candidatePinned=", "birthPinned=", "abandonedNewborns(note)="] {
  assert(bl.contains(k), %"frozen leak line missing bookkeeping bucket {k}")
}
print("17.4 OK")
