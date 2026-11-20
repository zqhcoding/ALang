#!al
# Parameter annotation runtime depth guard.
#
# The runtime callee-entry check validates scalar params (no numeric
# promotion) and user-class params (MRO-strict), but for list/set/dict
# params it only asserts the container shape. This guard pins the current
# shape: a list[int] param receiving ["a"] is NOT rejected at the call
# boundary. If the contract is later deepened to element-level runtime
# validation, flip the expectation here and in the ticket.
#
# Contract reference: the parameter-annotation constraint section of the
# language spec (every argument is checked against its annotation at the
# callee entry).

func G(xs : list[int]) {
    return xs.len
}

results = ""
ok = true

# Scalar and MRO faces stay enforced.
try {
    func_unused_wrapper = 0
    func Fd(x : float) { return x }
    Fd(1)
    results += "float-promote=ALLOWED "
    ok = false
} catch e : TypeError {
    results += "float-promote=deny "
}

# Container face: shape-only today (documented divergence).
try {
    G(["a"])
    results += "container-elem=ALLOWED"
} catch e : TypeError {
    results += "container-elem=deny"
}

<: results
assert(results.startsWith("float-promote=deny"), "float no-promotion regressed")
assert(results.endsWith("container-elem=ALLOWED"), "container face changed - resync ticket and spec")
