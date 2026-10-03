# Regression: os.system parks the calling coroutine with CoroBlockWithCleanup
# (no abandon hook) and the completion hub holds only the raw langCoro frame
# pointer. Cancelling the coroutine and dropping its handle freed the frame
# (the park registry pin is released at completion bookkeeping), so the late
# os.system completion then called CoroUnblock on freed memory (UAF) or on
# an innocent coroutine whose slab slot got reused. The abandoned park must
# keep the frame alive until the module's completion lands (or the module
# must cancel its wake source), and the late completion must be rejected
# harmlessly.
#
# POSIX only: the slow command is a POSIX shell pipeline.

import os
import sys
import time

if sys.platform == "windows" {
    <: "SKIP: POSIX-only test (sleep command via shell)\n"
    exit(0)
}

function SlowSystem() {
    return os.system("sleep 1")
}

c = co SlowSystem()

spins = 0
while c.state != "waiting" && spins < 500000 {
    spins = spins + 1
}
assert(c.state == "waiting", "os.system coroutine must park")

c.cancel()
try {
    c.result
    assert(false, "cancelled os.system must fault")
} catch e {
    assert(type(e).name == "CancelledError", "cancel class: " + type(e).name)
}

# Drop the handle so the DONE frame can be reclaimed, then churn fresh
# coroutines so its slab slot is reused before the abandoned system call
# completes and posts its wake.
c = 1

i = 0
while i < 64 {
    x = co function() {
        time.sleep(0.01)
        return 1
    }()
    x = 1
    i = i + 1
}

# Outlive the abandoned call: its late completion must not crash the
# process or corrupt any live coroutine (ASan flags the freed-frame touch).
time.sleep(1.5)

# Post-completion liveness: fresh spawn + observe + native call all healthy.
function Alive() {
    time.sleep(0.02)
    return os.system("exit 0")
}
a = co Alive()
assert(a.result == 0, "fresh os.system after late completion")

<: "PASS test_co_os_cancel_late_delivery\n"
