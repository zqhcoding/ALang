# Test signal module: waitSignal timeout semantics (SPEC 12.3.13)
import signal
import time

signal.enableSignals(["SIGUSR2"])

# Timeout elapses with no signal -> false
t0 = time.monotonicMs()
assert(signal.waitSignal("SIGUSR2", 200) == false)
elapsed = time.monotonicMs() - t0
# Waited at least ~200ms; generous upper bound to avoid flaky CI
assert(elapsed >= 180)
assert(elapsed < 5000)

# Top-level (non-coroutine) blocking wait also honors the timeout
t1 = time.monotonicMs()
assert(signal.waitSignal("SIGUSR2", 250) == false)
elapsed2 = time.monotonicMs() - t1
assert(elapsed2 >= 230)
assert(elapsed2 < 5000)

# timeoutMs = 0 is a pure non-blocking probe: returns immediately
t2 = time.monotonicMs()
assert(signal.waitSignal("SIGUSR2", 0) == false)
assert(time.monotonicMs() - t2 < 5000)

# A signal delivered during the wait wakes it early (before the deadline)
import os
function Killer() {
    time.sleep(0.3)
    os.kill(os.pid(), signal.number("SIGUSR2"))
    return 1
}
t3 = time.monotonicMs()
c = co Killer()
assert(signal.waitSignal("SIGUSR2", 10000) == true)
woken = time.monotonicMs() - t3
assert(woken < 9000)  # woken by the signal, not by the timeout

print("test_signal_wait_timeout: PASS")
