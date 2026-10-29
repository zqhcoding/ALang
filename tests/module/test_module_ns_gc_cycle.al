#!al
# test_module_ns_gc_cycle.al -- the namespace-reaping repro: module closures
# that capture their own namespace (MakeBound's inner function reads module
# globals through the outer scope) get stored on instances held only by dead
# frame residue, then allocation churn drives cycle rounds. Pre-fix the
# captured-namespace module gets reaped mid-run; post-fix it survives.

import ns_guard_mod_a as A
import ns_guard_mod_b as B

failures = 0

function Check(name, cond) {
  extern failures
  if cond {
    return void
  }
  failures = failures + 1
  <: %"FAIL: {name}\n"
  return void
}

function Churn(batch) {
  i = 0
  while i < 120 {
    ring = []
    inner = {}
    j = 0
    while j < 40 {
      node = [j, %"node-{batch}-{j}", inner]
      node.push(node)
      ring.push(node)
      inner[%"k{j}"] = node
      j += 1
    }
    ring.push(ring)
    i += 1
  }
  return void
}

# Baseline: the transitive chain answers.
assert(A.Chain(1) == 1, "chain baseline")
assert(B.ViaC(2) == 3, "mid baseline")

# Namespace-capturing closures parked on a holder object (the FA shape:
# a component stores a module-closure that captures the module namespace).
bound = B.NewBound()
bound2 = B.NewBound()
holder = {"fn": bound, "fn2": bound2, "tag": "holder"}
assert(holder["fn"](5) == 9, "bound closure baseline reads module state")
assert(holder["fn2"](1) == 5, "second bound closure baseline")

# Churn: cycle rounds run while the closures (and their captured namespace
# upvalues) are only reachable through `holder`, which after MakeBoundScope
# returns lives solely in frame residue and this local.
batch = 0
while batch < 8 {
  Churn(batch)
  Check(%"chain-alive-{batch}", A.Chain(1) == 4 + batch)
  Check(%"closure-alive-{batch}", holder["fn"](1) == 11 + 2 * batch)
  batch += 1
}

# The captured module namespace must still serve the whole chain.
assert(A.ChainCount() == 11, "leaf counter consistent after rounds")
Check("closure-still-bound", holder["fn"](0) == 25)

if failures > 0 {
  <: %"\n{failures} check(s) failed\n"
  exit(1)
}
<: "All module ns cycle-guard tests passed\n"
