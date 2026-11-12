# Guard (explicit cycle collect): reference cycles that pure RC cannot
# reclaim are gone after gc.collect("cycle") converges. The mode decides WHO
# reclaims: in rc mode the explicit root-marked seed walk is the only
# reclamation path (assert its freed ledger); under a process collector the
# automatic candidate/threshold rounds may reclaim during the churn - the
# contract is the islands are gone, live back at O(1). The polling loop
# churns, so a before/after live delta is meaningless across the window; the
# deterministic rc-mode signal is lastCollect.freed (accumulated across the
# convergence rounds). Intermediate convergence rounds keep the state pending.
import gc

i = 0
while i < 2000 {
    d = {}
    d["self"] = d
    d["pad"] = "x" + "y"
    i += 1
}

gc.collect("cycle")

done = false
j = 0
while j < 20000 {
    s = gc.stats()
    if s["lastCollect"]["state"] == "completed" || s["lastCollect"]["state"] == "truncated" {
        done = true
        break
    }
    j += 1
}
assert(done, "explicit collect never reached a terminal lastCollect state")

stAfter = gc.stats()
if gc.mode() == "rc" {
    assert(stAfter["lastCollect"]["freed"] > 1000, %"lastCollect.freed small: {stAfter['lastCollect']['freed']}")
    assert(stAfter["lastCollect"]["rounds"] >= 1, "no convergence rounds recorded")
    assert(stAfter["lastCollect"]["kind"] == "cycle", %"lastCollect.kind: {stAfter['lastCollect']['kind']}")
}
// Under a process collector the churn's candidate backlog drains through the
// PACED automatic rounds (candidate pins read as external margin to the
// explicit root-mark walk, so the explicit round leaves them to the automatic
// machinery and its convergence may honestly report truncated) - reclamation
// there is the process collector's contract, guarded by
// test_gc_cycle_round_reclaim and the memory suite.

print("gc.collect cycle reclaim OK")
