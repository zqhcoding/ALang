# Spec 17.3.3 (audit/findCycles/retainers): the two-step protocol - issue
# returns void, the report arrives via gc.result(), holders name the root.
import gc
class Node { next = void }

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
root = Node()
gc.retainers(root)
r = void
j = 0
while j < 100 {
  r = gc.result()
  if r != void && r.keys().contains("op") {
    break
  }
  j = j + 1
}
assert(r["op"] == "retainers", "report op")
assert(r["refcount"] >= 1, "rooted refcount")
assert(len(r["holders"]) >= 1, "holders named")
gc.audit()
au = Poll()
assert(au != void && au["op"] == "audit" && au.keys().contains("byType"), "audit shape")
gc.findCycles()
fc = Poll()
assert(fc != void && fc["op"] == "findCycles" && fc.keys().contains("islandCount"), "findCycles shape")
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
print("17.3.3 OK")
