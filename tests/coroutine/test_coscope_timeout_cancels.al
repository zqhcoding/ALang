# coScope.wait timeout must CANCEL the still-running children (SPEC 13.13.3),
# not just throw past them. The timeout used to propagate straight out of the
# join loop, leaving the children parked in their sleeps with nobody to wake
# them.
import time

cancelled = atomic(0)

function SlowChild() {
    extern cancelled
    try {
        time.sleep(5)
    } catch e {
        cancelled.add(1)
    }
    return "child"
}

scope = coScope()
scope.run(SlowChild)
scope.run(SlowChild)

try {
    scope.wait(100)
    assert(false, "scope.wait must time out")
} catch e {
    assert(type(e).name == "TimeoutError", "scope.wait threw: " + type(e).name)
}

# The cancellation is asynchronous (flags are set, force-wakes delivered at
# the children's next dispatch): give the delivery a moment.
time.sleep(0.3)
assert(cancelled.get() == 2, "timeout must cancel both children, cancelled=" + str(cancelled.get()))

<: "PASS coScope timeout cancels children"
