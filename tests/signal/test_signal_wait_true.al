# Test signal module: waitSignal true delivery + pending retention
# Self-delivery needs os.kill with user signals, which have no Windows
# counterpart (no kernel signal and no os.kill) - Windows delivery is
# exercised by test_signal_winch.al through the pty resize path.
import signal
import os
import time
import sys

if sys.platform == "windows" {
    print("SKIP: os.kill self-delivery is POSIX-only")
    exit(0)
}

signal.enableSignals(["SIGCONT"])

# Self-deliver and wait: the signal arrives while the wait is already parked
function Killer() {
    time.sleep(0.2)
    os.kill(os.pid(), signal.number("SIGCONT"))
    return 1
}
c = co Killer()
assert(signal.waitSignal("SIGCONT", 5000) == true)
assert(c.result == 1)

# Pending retention: a signal that arrives while nobody waits stays pending
# (coalesced) and is observable by the next wait/probe.
os.kill(os.pid(), signal.number("SIGCONT"))
time.sleep(0.15)  # let the watcher record the pending flag
assert(signal.waitSignal("SIGCONT", 0) == true)

# A probe right after the wait sees nothing left over
assert(signal.waitSignal("SIGCONT", 0) == false)

# Repeated enable of the same signal keeps one entry (union semantics)
signal.enableSignals(["SIGCONT"])
signal.enableSignals(["SIGCONT"])
os.kill(os.pid(), signal.number("SIGCONT"))
assert(signal.waitSignal("SIGCONT", 3000) == true)

# Unrelated signals do not wake each other
signal.enableSignals(["SIGALRM"])
function Killer2() {
    time.sleep(0.2)
    os.kill(os.pid(), signal.number("SIGALRM"))
    return 1
}
c2 = co Killer2()
t0 = time.monotonicMs()
assert(signal.waitSignal("SIGCONT", 400) == false)  # USR2 must not wake a USR1 wait
waited = time.monotonicMs() - t0
assert(waited >= 380)
assert(signal.waitSignal("SIGALRM", 3000) == true)  # the ALRM from Killer2 is still deliverable

print("test_signal_wait_true: PASS")
