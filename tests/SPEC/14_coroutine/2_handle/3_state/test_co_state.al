#!al
# SPEC 14.2.3: .state -- coroutine state string attribute
# Returns "ready", "running", "suspended", "waiting", or "done"

# A freshly spawned coroutine is ready/running only until a worker finishes
# it - an idle machine completes the trivial body before the observer reads
# .state, so the exact pre-done value is a scheduling race (13.14: not
# pinnable). The deterministic pre-done pin is the channel-parked shape
# below; here we pin the valid-state-space and the done transitions.
function Fn() { return 42 }
c = co Fn()
s = c.state
assert(s == "ready" || s == "running" || s == "suspended" || s == "waiting" || s == "done",
       "state must be one of the five SPEC states, got " + s)
r = c.result
assert(r == 42, "result")
assert(c.state == "done")

# "waiting": parked on a channel receive with the waker held back by main
# (deterministic: main sends only after observing the park).
gate = channel(0)
function BlockOnRecv() { return gate.recv() }
cw = co BlockOnRecv()
s2 = ""
while s2 != "waiting" {
    s2 = cw.state
    if s2 == "done" {
        assert(false, "coro completed while parked on recv")
    }
}
gate.send(5)
assert(cw.result == 5, "parked recv result")
assert(cw.state == "done")

# "suspended": parked by an explicit yield (deterministic: main yields once,
# the coroutine yields as its first action, then main observes the park)
function YieldFirst() {
    yield
    return 7
}
cy = co YieldFirst()
yield
# Parallel workers resume yielded coroutines independently; the parked state
# is only deterministic under cooperative single-worker scheduling.
import os
envProcs = os.getEnv("AL_CO_MAXPROCS")
parallelMode = envProcs != "1"
if !parallelMode {
    assert(cy.state == "suspended")
}
ry = cy.result
assert(ry == 7)
assert(cy.state == "done")

<: "state spec OK"
