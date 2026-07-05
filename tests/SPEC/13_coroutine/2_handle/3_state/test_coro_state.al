#!al
# SPEC §13.2.3: .state — coroutine state string attribute
# Returns "ready", "running", "suspended", "waiting", or "done"

function Fn() { return 42 }
c = co Fn()
s = c.state
assert(s == "ready" || s == "running")
r = c.result
assert(c.state == "done")

<: "state spec OK"
