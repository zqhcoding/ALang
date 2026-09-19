#!al
# SPEC §13.2.3: .state — coroutine state string attribute
# Returns "ready", "running", "suspended", "waiting", or "done"

function Fn() { return 42 }
c = co Fn()
s = c.state
assert(s == "ready" || s == "running")
r = c.result
assert(c.state == "done")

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
envProcs = os.getEnv("AL_MAXPROCS")
parallelMode = envProcs != "" && envProcs != "0" && envProcs != "1"
if !parallelMode {
    assert(cy.state == "suspended")
}
ry = cy.result
assert(ry == 7)
assert(cy.state == "done")

<: "state spec OK"
