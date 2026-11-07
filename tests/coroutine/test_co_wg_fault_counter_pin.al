#!al
# Pin (waitGroup x coroutine fault contract): a coroutine that faults
# before its done() never decrements the counter, so a bare wg.wait() on
# that group can never return - the quiescent watchdog aborts the process
# ~30s later (SPEC 14.10 does not define the fault interaction; see the
# filed ticket for the minimal hang repro). This test pins the surviving
# contract: the timeout form stays interruptible and rethrows TimeoutError,
# and the fault itself stays observable through the handle.
function Faulty() {
    x = void
    print(x.y)
}

wg = waitGroup()
wg.add(1)
h = co Faulty()

# Observe the fault through the handle (fault delivery contract).
sawFault = false
try {
    h.wait(5000)
} catch e {
    sawFault = true
}
assert(sawFault, "handle wait rethrows the coroutine fault")

# The counter leaked: only the timeout form returns control.
timedOut = false
try {
    wg.wait(1000)
} catch e : TimeoutError {
    timedOut = true
}
assert(timedOut, "wait(1000) on a fault-leaked counter rethrows TimeoutError")

# The group is not corrupted: clearing the leaked unit returns the counter
# to zero (leak accounting: the faulted coroutine never ran its done()).
wg.done()
try {
    wg.wait(1000)
} catch e : TimeoutError {
    assert(false, "counter reaches zero after the leaked unit is cleared")
}
print("PASS wg fault counter pin")
