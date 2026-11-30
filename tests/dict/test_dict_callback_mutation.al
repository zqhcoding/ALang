#!al
# Guard: dict traversal vs callback mutation. map/filter/reduce walk a
# snapshot captured before the first callback invocation, so put/pop inside
# the callback neither crashes the entry walk (rehash / compaction rebuild
# swaps the entry storage) nor changes which entries are visited, and new
# entries added during the callbacks are never followed. for-in over a dict
# iterates the live entry count fixed at loop start: body-driven inserts
# cannot extend the loop.

# ===== T1: put (rehash growth) during map =====
d = {}
for i : range(40) {
  d[%"k{i}"] = i
}
function Put(k, v) {
  extern d
  d[%"x{k}"] = v
  return v * 2
}
r = d.map(Put)
assert(r.len == 40, %"map with put callback must visit the original 40 entries, got: {r.len}")
assert(r["k0"] == 0 && r["k39"] == 78, %"map values must cover the original entries, got k0={r["k0"]} k39={r["k39"]}")
assert(d.len == 80, %"source dict keeps its own inserted entries, got: {d.len}")

# ===== T2: pop (compaction rebuild) during map =====
d2 = {}
for i : range(40) {
  d2[%"k{i}"] = i
}
function Popper(k, v) {
  extern d2
  d2.pop(k)
  return v * 2
}
r2 = d2.map(Popper)
assert(r2.len == 40, %"map with pop callback must visit the snapshot entries, got: {r2.len}")
assert(r2["k7"] == 14, %"map with pop callback must yield original values, got: {r2["k7"]}")

# ===== T3: put during filter =====
d3 = {}
for i : range(30) {
  d3[%"k{i}"] = i
}
function PutEven(k, v) {
  extern d3
  d3[%"x{k}"] = v
  return v % 2 == 0
}
r3 = d3.filter(PutEven)
assert(r3.len == 15, %"filter with put callback must test the original entries only, got: {r3.len}")
assert(r3["k2"] == 2 && r3["k28"] == 28, %"filter must keep original even entries, got: {r3}")

# ===== T4: put during reduce (with and without initial value) =====
d4 = {}
for i : range(30) {
  d4[%"k{i}"] = i
}
function AccPut(acc, k, v) {
  extern d4
  d4[%"r{k}"] = v
  return acc + v
}
s4 = d4.reduce(AccPut, 0)
assert(s4 == 435, %"reduce with put callback must fold the original values, got: {s4}")

d5 = {}
for i : range(1, 6) {
  d5[%"k{i}"] = i
}
function AccPut2(acc, k, v) {
  extern d5
  d5[%"r{k}"] = v
  return acc + v
}
s5 = d5.reduce(AccPut2)
assert(s5 == 15, %"reduce without initial value folds the original entries, got: {s5}")

# ===== T5: for-in over a dict must not follow body-driven inserts =====
d6 = {"a": 1}
seen = 0
caught6 = ""
try {
  for k : d6 {
    seen = seen + 1
    if seen > 50 {
      throw "for-in followed growth"
    }
    d6[k + "x"] = 1
  }
} catch e {
  caught6 = e
}
assert(caught6 == "", %"for-in over a dict must not follow body-driven inserts: {caught6}")
assert(seen == 1, %"for-in over a dict must visit the entries present at loop start, got: {seen}")

# ===== T6: removals during for-in keep the walk bounded and memory-safe =====
# A removed entry is never visited afterwards and the cursor keeps moving
# forward, so the loop terminates even when the body pops as it goes. No key
# may be visited twice.
d7 = {}
for i : range(10) {
  d7[%"k{i}"] = i
}
visitedKeys = []
for k : d7 {
  visitedKeys.append(k)
  d7.pop(k)
}
assert(visitedKeys.len <= 10, %"for-in with pop callback must stay within the loop-entry count, got: {visitedKeys.len}")
assert(d7.len == 10 - visitedKeys.len, %"popped entries leave exactly the unvisited ones, got: {d7.len} visited {visitedKeys.len}")
seen = {}
noDup = true
for k : visitedKeys {
  if seen.get(k, 0) == 1 {
    noDup = false
  }
  seen.put(k, 1)
}
assert(noDup, %"for-in must never revisit a key, got: {visitedKeys}")

# ===== T7: normal traversal is unchanged =====
d8 = {"a": 1, "b": 2, "c": 3}
acc = ""
for k : d8 {
  acc = acc + k
}
assert(acc == "abc")
assert(d8.map(function(k, v) { return v * 10 })["c"] == 30)

<: "PASS: dict traversal vs callback mutation"
