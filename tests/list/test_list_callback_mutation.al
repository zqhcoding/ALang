#!al
# Guard: list traversal vs callback mutation. map/filter/reduce walk a
# snapshot captured before the first callback invocation, so append/clear/pop
# inside the callback neither crashes the range-for over the live storage
# (vector reallocation / shrink) nor changes which elements are visited.
# for-in over a list iterates the element count fixed at loop start:
# body-driven appends cannot extend the loop.

# ===== T1: append during map =====
lst = [1, 2, 3]
function Grow(x) {
  extern lst
  lst.append(x)
  return x * 2
}
r = lst.map(Grow)
assert(r.len == 3, %"map with append callback must visit the original 3 elements, got: {r}")
assert(r[0] == 2 && r[1] == 4 && r[2] == 6, %"map results must cover the original elements, got: {r}")
assert(lst.len == 6, %"source list keeps its own appended elements, got len: {lst.len}")

# ===== T2: clear during map =====
lst2 = [10, 20, 30, 40, 50]
function Wipe(x) {
  extern lst2
  lst2.clear()
  return x + 1
}
r2 = lst2.map(Wipe)
assert(r2.len == 5, %"map with clear callback must visit the snapshot, got: {r2}")
assert(r2[4] == 51, %"map with clear callback must visit every original element, got: {r2}")

# ===== T3: append during filter =====
lst3 = [1, 2, 3, 4, 5, 6]
function GrowEven(x) {
  extern lst3
  lst3.append(x)
  return x % 2 == 0
}
r3 = lst3.filter(GrowEven)
assert(r3.len == 3, %"filter with append callback must test the original elements only, got: {r3}")
assert(r3[0] == 2 && r3[1] == 4 && r3[2] == 6, %"filter result must keep the original even values, got: {r3}")

# ===== T4: append/clear during reduce =====
lst4 = [1, 2, 3, 4, 5]
function GrowSum(acc, x) {
  extern lst4
  lst4.append(x)
  return acc + x
}
s4 = lst4.reduce(GrowSum, 0)
assert(s4 == 15, %"reduce with append callback must fold the original elements, got: {s4}")

lst5 = [1, 2, 3, 4, 5]
function WipeSum(acc, x) {
  extern lst5
  lst5.clear()
  return acc + x
}
s5 = lst5.reduce(WipeSum, 0)
assert(s5 == 15, %"reduce with clear callback must fold the original elements, got: {s5}")

# ===== T5: pop-and-drop during map (snapshot keeps visited values alive) =====
lst6 = [100, 200, 300, 400, 500]
function PopDrop(x) {
  extern lst6
  if lst6.len > 0 {
    lst6.pop()
  }
  return x * 2
}
r6 = lst6.map(PopDrop)
assert(r6.len == 5, %"map with pop callback must visit the original 5 elements, got: {r6}")
assert(r6[0] == 200 && r6[4] == 1000, %"map with pop callback must yield the original values, got: {r6}")

# ===== T6: for-in over a list must not follow body-driven appends =====
l7 = [7]
visits = 0
caught7 = ""
try {
  for x : l7 {
    visits = visits + 1
    if visits > 50 {
      throw "for-in followed growth"
    }
    l7.append(x)
  }
} catch e {
  caught7 = e
}
assert(caught7 == "", %"for-in over a list must not follow body-driven appends: {caught7}")
assert(visits == 1, %"for-in over a list must visit the elements present at loop start, got: {visits}")

# ===== T7: normal traversal is unchanged =====
a = [1, 2, 3, 4, 5]
assert(a.map(function(x) { return x * x }).len == 5)
assert(a.filter(function(x) { return x > 2 }).len == 3)
assert(a.reduce(function(acc, x) { return acc + x }, 0) == 15)
total = 0
for v : a {
  total = total + v
}
assert(total == 15)

<: "PASS: list traversal vs callback mutation"
