#!al
# Guard: signal waiter liveness family.
#   1. disableSignals wakes a parked WaitSignal promptly (the waiter ends
#      with the disabled-timeout outcome) - the wake path must supply the
#      pump reference or the waiter is freed under the resuming coroutine.
#   2. waitSignal inside a nested native callback refuses cleanly: the
#      registered waiter and its timer are torn down with the refusal, so
#      no orphan timer churns the event loop afterwards (subsequent waits
#      stay fast and the process stays responsive).
import signal
import sys
import time

if sys.platform == "windows" {
    <: "SKIP: the signal-wait contracts are POSIX-signal shaped\n"
    exit(0)
}

# ---- 1. disable wakes the parked waiter -------------------------------------
signal.enableSignals(["SIGCONT"])
outcome = {"woke": "", "done": false}
function Waiter() {
    woke = signal.waitSignal("SIGCONT", 10000)
    outcome["woke"] = woke == 1 ? "signal" : "disabled"
    outcome["done"] = true
    return void
}
task = co Waiter()
time.sleep(0.3)
assert(!outcome["done"], "the waiter must still be parked before the disable")
signal.disableSignals(["SIGCONT"])
deadline = time.monotonic() + 3.0
while !outcome["done"] && time.monotonic() < deadline {
    time.sleep(0.05)
}
assert(outcome["done"], "disableSignals must wake the parked waiter (hang guard)")
assert(outcome["woke"] == "disabled", %"the disabled waiter must end with the disabled outcome, got {outcome["woke"]}")

# ---- 2. nested-native waitSignal refuses without leaving orphans ------------
signal.enableSignals(["SIGCONT"])
caught = ""
try {
    [1].map(function(x) {
        return signal.waitSignal("SIGCONT", 200)
    })
} catch e {
    caught = type(e).name
}
assert(caught == "RuntimeError", %"a nested-native waitSignal must refuse with RuntimeError, got {caught}")

# No orphan timer may churn the loop afterwards: three normal short waits
# must each complete at their own timeout, promptly.
start = time.monotonic()
for i : range(3) {
    signal.waitSignal("SIGCONT", 100)
}
elapsed = time.monotonic() - start
assert(elapsed < 1.5, %"post-refusal waits must stay prompt (no orphan churn), took {elapsed}s")

print("PASS signal disable wake and nested refusal")
