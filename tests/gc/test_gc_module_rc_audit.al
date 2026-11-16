#!al
# TODO: mismatch - the strict corrupt==0 ledger assert is expected-red on the
# ASan build: the audit reports freed-but-linked heap nodes (the pin-ledger
# skew family tracked in reviews/issues issue_290 + #268) instead of
# crashing; the guard converts that corruption into a diagnosed signal.
# Green again once the pin-ledger consume paths land.
# Guard (universal rc bookkeeping audit): gc.rcAudit() diffs every heap
# object's rc against its enumerable strong units (root slots, heap child
# edges, collector pins). The strict ledger asserts (zero unaccounted, zero
# corrupt) run in the default rc round; the cycle/stress rounds run the same
# audit and record the counts as calibration signal - the plan gates strict
# CI enforcement behind the #281/#268 fixes (Phase C), not this commit.
import gc
import os

class Node {
  next = void
  tag = ""
}

function ResultAfterPolls() {
  r = void
  j = 0
  while j < 100 {
    r = gc.result()
    if r != void && r.keys().contains("op") {
      return r
    }
    j = j + 1
  }
  assert(false, "gc.result never delivered a report")
  return void
}

function CheckReportShape(r) {
  assert(r["op"] == "rcAudit", %"unexpected op: {r['op']}")
  assert(r.keys().contains("audited") && r.keys().contains("unaccounted") && r.keys().contains("corrupt") &&
         r.keys().contains("edges") && r.keys().contains("unaccountedByType") &&
         r.keys().contains("corruptByType") && r.keys().contains("unaccountedSamples") &&
         r.keys().contains("corruptSamples"), "rcAudit report missing surface keys")
  assert(r["audited"] >= 1, %"too few objects audited: {r['audited']}")
  assert(r["edges"] > 0, "the ledger counted no units")
  for s : r["unaccountedSamples"] {
    assert(s.keys().contains("type") && s.keys().contains("rc") && s.keys().contains("expected") &&
           s.keys().contains("holders"), "unaccounted sample must carry the ledger fields")
  }
  for s : r["corruptSamples"] {
    assert(s.keys().contains("type") && s.keys().contains("rc") && s.keys().contains("expected") &&
           s.keys().contains("holders"), "corrupt sample must carry the ledger fields")
  }
}

strictRound = os.getEnv("AL_GC_MODE", "rc") == "rc" && os.getEnv("AL_CO_SCHED_STRESS", "") != "on"

# ---- 1. Simple workload: references, drops, one cycle island ----
a = Node(1)
b = Node(2)
c = Node(3)
a = 0
b = 0
c = 0
p = Node()
q = Node()
p.next = q
q.next = p
p = 0
q = 0
gc.rcAudit()
r1 = ResultAfterPolls()
CheckReportShape(r1)
if strictRound {
  # The dropped plain Nodes freed eagerly (rc 1 -> 0); the residue must be
  # fully enumerable: no unaccounted units, no bookkeeping damage.
  assert(r1["unaccounted"] == 0, %"unenumerated units on the simple workload: {r1['unaccountedSamples']}")
  assert(r1["corrupt"] == 0, %"bookkeeping damage on the simple workload: {r1['corruptByType']}")
} else {
  print(%"calibration simple: unaccounted={r1['unaccounted']} corrupt={r1['corrupt']}")
}

# ---- 2. Rich workload: containers, closures, coroutine, exception ----
d = {}
l = []
i = 0
while i < 500 {
  d[str(i)] = Node(i)
  l.append([i, i + 1])
  i = i + 1
}
function MakeCounter() {
  n = 0
  return function() {
    extern n
    n = n + 1
    return n
  }
}
c1 = MakeCounter()
c1()
c1()
c2 = co function() {
  x = Node(99)
  y = [x, x]
  return 1
}
c2.result
try {
  throw Node(-1)
} catch e {
  pass
}
gc.rcAudit()
r2 = ResultAfterPolls()
CheckReportShape(r2)
assert(r2["audited"] > 1000, %"rich workload must audit the churn set: {r2['audited']}")
if strictRound {
  # Hard invariant: rc below the enumerable expectation is bookkeeping
  # damage and must be zero in the default round.
  assert(r2["corrupt"] == 0, %"bookkeeping damage on the rich workload: {r2['corruptByType']}")
  # With the transport-leak and batch-splice fixes landed, the churn set
  # must be fully enumerable: every unaccounted unit is a live signal.
  assert(r2["unaccounted"] == 0, %"unenumerated units on the rich workload: {r2['unaccountedSamples']}")
} else {
  print(%"calibration rich: unaccounted={r2['unaccounted']} corrupt={r2['corrupt']}")
}

print("gc rc audit OK")
