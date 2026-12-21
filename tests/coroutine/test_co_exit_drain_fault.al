#!al
# Guard: the exit-drain fault contract. A child that runs to completion
# during the exit drain and faults unobserved carries exit code 1 - the same
# unobserved-fault contract the parallel form applies (SPEC 14.6). The main
# file (test_co_exit_drain.al) pins the exit-0 surface; this variant pins
# the fault surface. Never passes before the exit drain exists under
# AL_CO_MN=0 (the child was dropped silently).
import time

res = [0]
child = co (function() {
    res[0] = 1
    throw RuntimeError("drained child fault")
})()
deadline = time.monotonicMs() + 20
while time.monotonicMs() < deadline {
}
<: "main done, fault surfaced at exit: " + str(res[0])
