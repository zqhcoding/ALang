#!al
# test_module_ns_gc_lifecycle.al -- module namespace lifetime under GC rounds
# (the guard suite for the namespace-reaping defect). The leaf module
# ns_guard_mod_c is imported ONLY transitively (entry -> a -> b -> c): its
# namespace's holders are the middle/root module namespaces themselves, all of
# which go through the module-frame recycle's candidate window. A reference-
# accounting defect there let cycle rounds reap the leaf namespace mid-run;
# every later access through the chain then failed. Post-fix the whole chain
# survives every round. All leaf state is reached through b/a re-exports.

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

# Allocation churn: builds and drops self-referencing containers, dicts and
# class instances (the downstream-consumer allocation shape) so GC thresholds
# fire and cycle rounds process the buffered module-namespace candidates.
function Churn(batch) {
  i = 0
  while i < 120 {
    ring = []
    inner = {}
    j = 0
    while j < 40 {
      node = [j, %"node-{batch}-{j}", inner]
      node.push(node)          # self-reference: a genuine cycle candidate
      ring.push(node)
      inner[%"k{j}"] = node
      j += 1
    }
    ring.push(ring)            # ring-level cycle
    i += 1
  }
  return void
}

# ---- case 1: baseline chain over the transitive namespaces ----
assert(A.Chain(1) == 1, "chain bump through a->b->c returns 1")
assert(B.ViaC(2) == 3, "mid-module bump reaches the same leaf counter")
assert(A.ChainCount() == 3, "chain count reads the same leaf state")
A.ChainTrack("baseline", true)
assert(B.CItemsLen() == 2, "leaf list records the baseline entry")
assert(B.CNote("baseline") == true, "leaf dict write visible cross-chain")

# ---- case 2: state identity across bindings ----
B.Track("identity", 7)
assert(B.CNote("identity") == 7, "a-binding and b-binding hit the same namespace")
w = A.ChainWidget("guard")
assert(w.Click(3) == 3, "leaf class instantiable through the chain")
assert(B.CItemsLen() == 3, "identity entry recorded in the leaf list")

# ---- case 3: churn bursts drive GC rounds; the chain must survive each ----
batch = 0
while batch < 8 {
  Churn(batch)
  # The transitively-imported leaf is the canary: its only holders are the
  # other module namespaces (candidates), so a reaping defect shows here.
  Check(%"chain-alive-after-burst-{batch}", A.Chain(1) == 4 + batch)
  Check(%"mid-alive-after-burst-{batch}", B.CCount() == 4 + batch)
  Check(%"leaf-state-after-burst-{batch}", B.CItemsLen() == 3)
  batch += 1
}
assert(A.ChainCount() == 11, "leaf counter accumulated exactly across all bursts")

# ---- case 4: state continuity through the chain after churn ----
A.ChainTrack("post", "done")
Check("post-churn-dict-write", B.CNote("post") == "done")
Check("post-churn-label", A.ChainLabel() == %"c:count=11 items=4 stage=init")
w2 = B.NewWidget("after")
w2.Click(5)
Check("post-churn-widget", w2.clicks == 5 && w2.label == "after")

# ---- case 5: namespace identity after GC rounds (dedup still one object) ----
before = A.ChainCount()
B.ViaC(10)
Check("identity-after-rounds", A.ChainCount() == before + 10)

if failures > 0 {
  <: %"\n{failures} namespace-lifecycle check(s) failed\n"
  exit(1)
}
<: "All module namespace GC lifecycle tests passed\n"
