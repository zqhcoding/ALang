# Spec 17.3.4/17.5.3 (snapshot/diff/rcAudit): archive + diff, corrupt==0
# TODO: mismatch - the strict corrupt==0 ledger assert is expected-red on the
# ASan build: the audit reports freed-but-linked heap nodes (the pin-ledger
# skew family tracked in reviews/issues issue_290 + #268) instead of
# crashing; the guard converts that corruption into a diagnosed signal.
# Green again once the pin-ledger consume paths land.
# hard invariant, the ledger balances on a cycle-free workload.
import gc

function Poll() {
  r2 = void
  k = 0
  while k < 100 {
    r2 = gc.result()
    if r2 != void && r2.keys().contains("op") {
      return r2
    }
    k = k + 1
  }
  return void
}
st0 = gc.snapshot()
r0 = Poll()
assert(r0["op"] == "snapshot" && r0.keys().contains("id"), "snapshot id")
gc.diff(r0["id"])
d0 = Poll()
assert(d0["op"] == "diff", "diff op")
gc.rcAudit()
ra = Poll()
assert(ra["op"] == "rcAudit", "rcAudit op")
assert(ra["corrupt"] == 0, %"bookkeeping damage: {ra['corruptSamples']}")
assert(ra["audited"] > 0 && ra["edges"] > 0, "ledger populated")
for k : ["audited", "unaccounted", "corrupt", "edges", "unaccountedByType", "corruptByType",
         "unaccountedSamples", "corruptSamples"] {
  assert(ra.keys().contains(k), %"rcAudit report missing key {k}")
}
print("17.3.4 OK")
