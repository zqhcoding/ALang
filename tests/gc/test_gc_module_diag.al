# Guard (gc diagnostic rounds): the read-only surface over the quiesced
# heap. Two-step by construction - the issuing call registers the op and
# returns void (the calling thread is inside a native frame with an active
# GcGuard, so it cannot arrive mid-call), the round runs at the issuing
# thread's next dispatch cadence window, and gc.result() delivers the report
# (dict when ready, void while the window is still ahead). Covers:
#   - audit: the unreachable-retained census (unmarked, rc>0 - the last dict
#     of the churn stays root-reachable via the loop variable, so 99 of 100)
#   - findCycles: the trial-deletion verdict's island record (v1 grouping =
#     the dead set per round, not per-SCC)
#   - retainers: the live pair names its heap holder
#   - snapshot/diff: the live-set baseline and the per-bucket delta
#   - auditObject: the rc vs enumerable-edges accounting
#   - result with nothing pending: void
import gc

// Polls gc.result() until the report lands (the round runs within a cadence
// window of the issuing statement).
function DiagResult() {
    j = 0
    while j < 10000 {
        r = gc.result()
        if r != void {
            return r
        }
        j += 1
    }
    assert(false, "diagnostic report never landed")
    return void
}

// audit: a retained self-cycle island shows up as unreachable-retained
i = 0
while i < 100 {
    d = {}
    d["self"] = d
    i += 1
}
gc.audit()
r = DiagResult()
assert(r["op"] == "audit", %"op: {r['op']}")
assert(r["total"] >= 50, %"audit total small: {r['total']}")
assert(r["byType"]["dict"] >= 50, %"audit dict bucket: {r['byType']['dict']}")

// findCycles: island groups (1-member self-cycle dicts)
gc.findCycles()
r = DiagResult()
assert(r["op"] == "findCycles", %"op: {r['op']}")
// v1 grouping = the trial-deletion dead set (one group per round over the
// seed batch), not per-SCC: the self-cycles merge into one island record.
// Under a process collector the candidate/threshold rounds may have
// reclaimed the churn's islands before the diag round - the assertion is
// the rc-mode contract (the break-a-cycle-tool default).
if gc.mode() == "rc" {
    assert(r["islandCount"] >= 1, "no islands recorded")
    members = 0
    for isl : r["islands"] {
        members += isl["members"]
    }
    assert(members >= 50, %"island members small: {members}")
}

// retainers: a LIVE pair names its heap holder
class Node {
    next = void
}
n1 = Node()
n2 = Node()
n1.next = n2
n2.next = n1
gc.retainers(n2)
r = DiagResult()
assert(r["op"] == "retainers")
found = false
for h : r["holders"] {
    if h.keys().contains("heap") {
        if h["heap"].contains("Node@") {
            found = true
        }
    }
}
assert(found, %"expected a heap holder naming Node, got {r['holders']}")
assert(r["refcount"] >= 2, %"refcount: {r['refcount']}")
assert(r["expectedIn"] >= 1, %"expectedIn: {r['expectedIn']}")

// snapshot + diff
gc.snapshot()
s1 = DiagResult()
assert(s1["op"] == "snapshot", %"op: {s1['op']}")
id = s1["id"]
keep = []
i = 0
while i < 300 {
    keep.append({})
    i += 1
}
gc.diff(id)
r = DiagResult()
assert(r["op"] == "diff")
assert(r["byType"]["dict"] >= 300, %"diff dict delta: {r['byType']['dict']}")

// auditObject: rc accounting on a live node
gc.auditObject(n2)
r = DiagResult()
assert(r["op"] == "auditObject")
assert(r["refcount"] >= 2, %"auditObject refcount: {r['refcount']}")

// result with nothing pending: void
r = gc.result()
assert(r == void, %"stale result: {r}")

print("gc diag surface OK")
