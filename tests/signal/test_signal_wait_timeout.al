# Test signal module: waitSignal timeout semantics (SPEC 12.3.13)
# The timeout/probe blocks run on both platforms using a platform-conditional
# signal name. The delivery-wakes-early block needs os.kill self-delivery
# (POSIX user signals) - Windows delivery is covered by test_signal_winch.al.
import signal
import time
import sys

sig = "SIGUSR2"
if sys.platform == "windows" {
    sig = "SIGBREAK"
}

signal.enableSignals([sig])

# Timeout elapses with no signal -> false
t0 = time.monotonicMs()
assert(signal.waitSignal(sig, 200) == false)
elapsed = time.monotonicMs() - t0
# Waited at least ~200ms; generous upper bound to avoid flaky CI
assert(elapsed >= 180)
assert(elapsed < 5000)

# Top-level (non-coroutine) blocking wait also honors the timeout
t1 = time.monotonicMs()
assert(signal.waitSignal(sig, 250) == false)
elapsed2 = time.monotonicMs() - t1
assert(elapsed2 >= 230)
assert(elapsed2 < 5000)

# timeoutMs = 0 is a pure non-blocking probe: returns immediately
t2 = time.monotonicMs()
assert(signal.waitSignal(sig, 0) == false)
assert(time.monotonicMs() - t2 < 5000)

if sys.platform == "windows" {
    print("test_signal_wait_timeout: PASS (windows timeout/probe path)")
    exit(0)
}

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
