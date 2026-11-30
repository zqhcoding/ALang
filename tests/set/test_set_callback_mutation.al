#!al
# Guard: set traversal vs callback mutation. set.map/filter walk a snapshot
# captured before the first callback invocation, so add/remove inside the
# callback neither crashes the member walk (hash table growth reallocates the
# bucket storage) nor changes which members are visited.

# ===== T1: add during map =====
s = {1, 2, 3, 4, 5}
function Grow(m) {
  extern s
  s.add(m * 100)
  return m * 2
}
r = s.map(Grow)
assert(r.len == 5, %"map with add callback must visit the original 5 members, got: {r.len}")
assert(r.contains(2) && r.contains(10), %"map results must cover the original members")
assert(s.len == 10, %"source set keeps its own added members, got: {s.len}")

# ===== T2: remove during map =====
s2 = {1, 2, 3, 4, 5, 6, 7, 8}
function RemoveSelf(m) {
  extern s2
  s2.remove(m)
  return m + 1
}
r2 = s2.map(RemoveSelf)
assert(r2.len == 8, %"map with remove callback must visit the snapshot members, got: {r2.len}")
assert(r2.contains(9), %"map with remove callback must yield original values")

# ===== T3: add during filter =====
s3 = {1, 2, 3, 4, 5, 6}
function GrowEven(m) {
  extern s3
  s3.add(m)
  return m % 2 == 0
}
r3 = s3.filter(GrowEven)
assert(r3.len == 3, %"filter with add callback must test the original members only, got: {r3.len}")
assert(r3.contains(2) && r3.contains(4) && r3.contains(6))

# ===== T4: normal traversal is unchanged =====
s4 = {10, 20, 30}
r4 = s4.map(function(m) { return m - 9 })
assert(r4.len == 3 && r4.contains(1) && r4.contains(11) && r4.contains(21),
       %"map over a set must yield shifted members, got: {r4}")
r5 = s4.filter(function(m) { return m > 15 })
assert(r5.len == 2)

<: "PASS: set traversal vs callback mutation"
