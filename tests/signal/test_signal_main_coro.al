# Test signal module: non-coroutine (top-level) blocking waits (SPEC 12.3.13)
# At top level waitSignal blocks the calling thread on the registry condvar;
# the watcher thread records pending and notifies. Timeout still applies.
import signal
import os
import time

signal.enableSignals(["SIGHUP", "SIGWINCH"])

# Blocking timeout: nothing delivers SIGHUP, wait returns false after ~250ms
t0 = time.monotonicMs()
assert(signal.waitSignal("SIGHUP", 250) == false)
elapsed = time.monotonicMs() - t0
assert(elapsed >= 230)
assert(elapsed < 5000)

# Pre-arrived pending is consumed immediately by the blocking wait, including
# an infinite wait: delivery comes from a child process while the VM thread
# is free to spawn it before parking.
os.system(%"sleep 0.3 && kill -{signal.number("SIGWINCH")} {os.pid()}")
t1 = time.monotonicMs()
assert(signal.waitSignal("SIGWINCH", -1) == true)
assert(time.monotonicMs() - t1 < 10000)

# Disable fails a signal cleanly: pending is cleared, next wait errors
signal.disableSignals(["SIGHUP"])
try {
    signal.waitSignal("SIGHUP", 0)
    assert(false)
} catch e {
    assert(true)
}
signal.enableSignals(["SIGHUP"])
assert(signal.waitSignal("SIGHUP", 0) == false)

print("test_signal_main_coro: PASS")
