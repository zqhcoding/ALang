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
assert(cy.state == "suspended")
ry = cy.result
assert(ry == 7)
assert(cy.state == "done")

<: "state spec OK"
