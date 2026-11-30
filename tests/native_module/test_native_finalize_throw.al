#!al
# Guard: a native __finalize that throws must never escape the destroy
# cascade. SPEC: finalizer exceptions are reported as diagnostics and the
# script continues; collection must keep working afterwards (the round and
# barrier state must not wedge). Probes the rc-destroy path and the explicit
# full-round path; the reported diagnostic goes to stderr.
import testNativeMod
import gc

# Form 1: rc-destroy path - drop the parked object, the cascade reaches the
# throwing finalizer. The exception is swallowed (diagnostic only); the
# script continues.
holder = testNativeMod.make_throwing_finalizer_obj()
holder.obj = void
gc.collect("full")

# Collection still works: a full round runs and reclaims normally.
gc.collect("full")
gc.collect("full")

# Form 2: a fresh throwing-finalizer object dropped while an explicit full
# round runs - the sweep's defer leg also dispatches native finalizers.
holder2 = testNativeMod.make_throwing_finalizer_obj()
holder2.obj = void
gc.collect("full")

# The VM is still fully functional after both paths.
s = 0
for i : range(100) {
  s = s + i
}
assert(s == 4950, %"the script must continue normally after finalizer throws, got: {s}")

<: "PASS: native finalize throw contract"
