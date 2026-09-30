# Pin: a fault that surfaces while the PUMP (not the observer) drives the
# faulting slice is contained on the handle, not fatal - the observer's
# later .result delivers it catchably (uniform with the parallel deferred
# contract, SPEC 13.14). Under the single-worker runtime this used to kill
# the process at the scheduling point even though a try/catch was in place;
# the containment makes the timing of "who ran the faulting slice"
# unobservable, as 13.14 requires.

import time

# 1. the faulting coroutine runs while main is parked at a scheduling point;
#    the pump round-robin drives its slice. The observation happens after.
h1 = co function() {
  time.sleep(0.02)
  throw Exception("pump-fault")
}
time.sleep(0.1)
got1 = ""
try {
  h1.result
} catch e {
  got1 = type(e).name + "|" + e.message
}
assert(got1.startsWith("RuntimeError|"), "contained fault class: " + got1)
assert(got1.find("pump-fault") != -1, "contained fault message: " + got1)

# 2. same shape through waitAll: the faulted target is observed after the
#    pump already surfaced its fault.
h2 = co function() {
  time.sleep(0.02)
  throw Exception("pump-fault-2")
}
time.sleep(0.1)
got2 = ""
try {
  waitAll([h2])
  assert(false, "waitAll must rethrow")
} catch e {
  got2 = type(e).name
}
assert(got2 == "RuntimeError", "waitAll contained class: " + got2)

# 3. a genuinely unobserved pump fault still terminates the process (the
#    deferred fatal) - covered by test_co_fault_unobserved_fatal in the
#    default runtime; here we only pin that OBSERVED faults are catchable.

print("PASS pump fault containment")
