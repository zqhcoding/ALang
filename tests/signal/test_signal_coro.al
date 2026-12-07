# Test signal module: waits from inside coroutines
# Coroutine-context waits park via the event loop and resume on delivery.
# The self-delivery scenarios use os.kill with SIGCONT/SIGALRM, which have no
# Windows delivery path (no kernel signal, no os.kill) - there the coroutine
# parking/timeout mechanics are exercised through the synthetic SIGWINCH
# (event-driven delivery is covered by test_signal_winch.al).
import signal
import os
import time
import sys

if sys.platform == "windows" {
    signal.enableSignals(["SIGWINCH"])
    assert(signal.waitSignal("SIGWINCH", 0) == false)
    function Timeouter() {
        return signal.waitSignal("SIGWINCH", 150)
    }
    t = co Timeouter()
    assert(t.result == false)
    print("test_signal_coro: PASS (windows timeout path; delivery covered by test_signal_winch)")
    exit(0)
}

signal.enableSignals(["SIGCONT", "SIGALRM"])

# Basic parked wait woken by a killer coroutine
function Waiter() {
    return signal.waitSignal("SIGCONT", 5000)
}
function Killer() {
    time.sleep(0.2)
    os.kill(os.pid(), signal.number("SIGCONT"))
    return 1
}
w = co Waiter()
k = co Killer()
assert(w.result == true)
assert(k.result == 1)

# Timeout path inside a coroutine
function Timeouter() {
    return signal.waitSignal("SIGALRM", 150)
}
t = co Timeouter()
assert(t.result == false)

# Two coroutines waiting on the SAME signal both wake from one delivery
function NamedWaiter(sigName) {
    return signal.waitSignal(sigName, 5000)
}
wa = co NamedWaiter("SIGALRM")
wb = co NamedWaiter("SIGALRM")
time.sleep(0.1)  # both parked before the kill
os.kill(os.pid(), signal.number("SIGALRM"))
assert(wa.result == true)
assert(wb.result == true)
assert(signal.waitSignal("SIGALRM", 0) == false)  # one delivery woke both

# Concurrent waits on DIFFERENT signals wake independently
function WaitUsr1() {
    return signal.waitSignal("SIGCONT", 5000)
}
function KillUsr2() {
    time.sleep(0.2)
    os.kill(os.pid(), signal.number("SIGALRM"))
    return 1
}
a = co WaitUsr1()
b = co KillUsr2()
time.sleep(0.1)
assert(signal.waitSignal("SIGALRM", 3000) == true)  # b's kill arrives here
assert(a.result == false)                            # a times out: no USR1 was sent

print("test_signal_coro: PASS")
