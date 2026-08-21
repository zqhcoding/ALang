#!al
# GC regression: finalizer must not cause recursive FreeObject during sweep.
#
# Background: SweepPhase adds unreachable objects to toFree, then calls
# __finalize on each. A finalizer that clears an attribute holding a
# reference to another object in toFree triggers GcUnref on that object.
# Without pinning refcounts, GcUnref would recursively FreeObject the
# referenced object while the sweep iteration is still running, causing
# use-after-free on the toFree vector.
#
# The fix pins all refcounts to 0x7FFFFFFF before calling any finalizer,
# so GcUnref during a finalizer merely decrements the pinned count instead
# of triggering recursive FreeObject.
#
# This test creates pairs {A, B} where A.ref = B and A.__finalize clears
# A.ref. Under ALANG_GC_THRESHOLD=1, Collect fires on every allocation,
# so each pair is swept immediately after creation.

import testNativeMod

function Check(name, cond) {
  if cond {
    <: "OK: " + name + "\n"
  } else {
    <: "FAIL: " + name + "\n"
    exit(1)
  }
}

# ---- Test 1: basic finalizing pair ----
# Create pairs and immediately drop them; GC must sweep A (running
# __finalize which clears A.ref) without crashing.
i = 0
while i < 300 {
  pair = testNativeMod.make_finalizing_pair()
  a = pair[0]
  b = pair[1]
  Check("pair_vals_" + str(i), a.value == 1 && b.value == 2)
  # Drop references — both become unreachable, GC collects both.
  # A's __finalize runs during sweep and clears A.ref (drops B's RC).
  i = i + 1
}
<: "OK: finalizing pairs survived 300 iterations\n"

# ---- Test 2: chain of finalizing pairs ----
# Create N pairs in a list, then drop the list. All pairs become
# unreachable simultaneously; sweep must process all finalizers safely.
i = 0
while i < 100 {
  pairs = []
  j = 0
  while j < 10 {
    pairs.append(testNativeMod.make_finalizing_pair())
    j = j + 1
  }
  # Verify all pairs are intact
  j = 0
  while j < 10 {
    p = pairs[j]
    Check("chain_" + str(i) + "_" + str(j), p[0].value == 1 && p[1].value == 2)
    j = j + 1
  }
  # Drop all references — sweep runs finalizers on 10 objects simultaneously
  pairs = []
  i = i + 1
}
<: "OK: chain of finalizing pairs survived 100 iterations\n"

# ---- Test 3: finalizing pair interleaved with allocation churn ----
# Create pairs, allocate garbage between them, then drop all.
# GC fires on every allocation; the finalizer path is exercised
# under maximum pressure.
i = 0
while i < 200 {
  pair = testNativeMod.make_finalizing_pair()
  # Allocate garbage to force GC cycles
  junk = []
  j = 0
  while j < 5 {
    junk.append({"k": j, "v": "x" + str(j)})
    j = j + 1
  }
  # Drop pair — finalizer runs during the sweep triggered by junk allocs
  i = i + 1
}
<: "OK: finalizing pair + churn survived 200 iterations\n"

<: "PASS: GC finalizer pin tests\n"
exit(0)
