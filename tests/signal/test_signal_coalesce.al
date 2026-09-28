# Test signal module: coalescing (SPEC 12.3.13)
# Multiple occurrences of the same signal while pending collapse into ONE
# delivery: each signal has a single pending flag, cleared on consumption.
# Coalescing is observable only through os.kill self-delivery, which has no
# Windows counterpart (no kernel user signals and no os.kill).
import signal
import os
import time
import sys

if sys.platform == "windows" {
    print("SKIP: os.kill self-delivery is POSIX-only")
    exit(0)
}

signal.enableSignals(["SIGUSR2", "SIGWINCH"])

# Two rapid kills -> one coalesced pending -> exactly one delivery
os.kill(os.pid(), signal.number("SIGUSR2"))
os.kill(os.pid(), signal.number("SIGUSR2"))
time.sleep(0.15)  # let the watcher settle with no waiter registered

assert(signal.waitSignal("SIGUSR2", 3000) == true)   # the coalesced pair
assert(signal.waitSignal("SIGUSR2", 0) == false)     # no second delivery survived

# Bursts coalesce across different signals independently
os.kill(os.pid(), signal.number("SIGUSR2"))
os.kill(os.pid(), signal.number("SIGUSR2"))
os.kill(os.pid(), signal.number("SIGWINCH"))
os.kill(os.pid(), signal.number("SIGWINCH"))
time.sleep(0.15)

assert(signal.waitSignal("SIGWINCH", 3000) == true)
assert(signal.waitSignal("SIGWINCH", 0) == false)
assert(signal.waitSignal("SIGUSR2", 3000) == true)
assert(signal.waitSignal("SIGUSR2", 0) == false)

# A signal raised many times while parked delivers as a single wake: the
# burst completes BEFORE the wait starts, so all 10 kills collapse into one
# pending flag consumed by exactly one delivery.
function BurstKiller() {
    i = 0
    while i < 10 {
        os.kill(os.pid(), signal.number("SIGUSR2"))
        i = i + 1
    }
    return 1
}
c = co BurstKiller()
assert(c.result == 1)
time.sleep(0.15)  # let the watcher settle with no waiter registered
assert(signal.waitSignal("SIGUSR2", 3000) == true)
assert(signal.waitSignal("SIGUSR2", 0) == false)

print("test_signal_coalesce: PASS")
