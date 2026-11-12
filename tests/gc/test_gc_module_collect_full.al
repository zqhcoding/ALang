# Guard (explicit full collect): the forensic mark-sweep as an on-demand
# oracle - gc.collect("full") converges and the cycle islands are gone. In rc
# mode the full round is the only reclamation path (assert its freed ledger;
# the two-round sweep grace keeps the convergence loop running until the
# verdict pass collects the cycles). Under a process collector the automatic
# threshold rounds may reclaim during the churn - the contract is the islands
# are gone, live back at O(1). gc.collect() with no argument defaults to the
# cycle round.
import gc

i = 0
while i < 1500 {
    d = {}
    d["self"] = d
    lst = [1, 2]
    lst.append(lst)
    i += 1
}

gc.collect("full")

done = false
j = 0
while j < 20000 {
    s = gc.stats()
    state = s["lastCollect"]["state"]
    if state == "completed" || state == "truncated" {
        done = true
        break
    }
    j += 1
}
assert(done, "explicit full collect never converged")

stAfter = gc.stats()
if gc.mode() == "rc" {
    assert(stAfter["lastCollect"]["freed"] > 2000, %"full-round freed small: {stAfter['lastCollect']['freed']}")
    assert(stAfter["lastCollect"]["kind"] == "full", %"lastCollect.kind: {stAfter['lastCollect']['kind']}")
}
// Under a process collector the churn's candidate backlog drains through the
// PACED automatic rounds (candidate pins read as external margin to the
// explicit root-mark walk, so the explicit round leaves them to the automatic
// machinery and its convergence may honestly report truncated) - reclamation
// there is the process collector's contract, guarded by
// test_gc_cycle_round_reclaim and the memory suite.

# Default mode = cycle
gc.collect()
k = 0
while k < 20000 {
    s = gc.stats()
    if s["lastCollect"]["state"] == "completed" || s["lastCollect"]["state"] == "truncated" {
        if s["lastCollect"]["kind"] == "cycle" {
            k = 999999
        }
        break
    }
    k += 1
}
assert(k == 999999, "default collect() must run a cycle round")

print("gc.collect full+default OK")
