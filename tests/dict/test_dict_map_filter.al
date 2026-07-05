# Test: Dict map, filter, reduce
# Covers: map(func), filter(func), reduce(func), reduce(func, initial), chaining

# ===== map =====
function DoubleVal(k, v) {
  return v * 2
}
d1 = {"a": 1, "b": 2, "c": 3}
r1 = d1.map(DoubleVal)
assert(r1.len == 3)
assert(r1["a"] == 2)
assert(r1["b"] == 4)
assert(r1["c"] == 6)

function AddPrefix(k, v) {
  return k + ": " + v
}
d2 = {"name": "Alice", "city": "NYC"}
r2 = d2.map(AddPrefix)
assert(r2.len == 2)

# ===== filter =====
function IsEven(k, v) {
  return v % 2 == 0
}
d3 = {"a": 1, "b": 2, "c": 3, "d": 4}
r3 = d3.filter(IsEven)
assert(r3.len == 2)
assert(r3["b"] == 2)
assert(r3["d"] == 4)

function KeyStartsWithA(k, v) {
  return k[0] == "a"
}
d4 = {"apple": 1, "banana": 2, "avocado": 3}
r4 = d4.filter(KeyStartsWithA)
assert(r4.len == 2)

# ===== reduce =====
function SumAll(acc, k, v) {
  return acc + v
}
d5 = {"a": 1, "b": 2, "c": 3}
assert(d5.reduce(SumAll, 0) == 6)
assert(d5.reduce(SumAll, 10) == 16)

function MultiplyAll(acc, k, v) {
  return acc * v
}
d6 = {"a": 2, "b": 3, "c": 4}
assert(d6.reduce(MultiplyAll, 1) == 24)

# ===== map/filter chaining =====
function IsPositive(k, v) {
  return v > 0
}
d7 = {"a": -1, "b": 2, "c": -3, "d": 4}
r5 = d7.filter(IsPositive).map(DoubleVal)
assert(r5.len == 2)
assert(r5["b"] == 4)
assert(r5["d"] == 8)