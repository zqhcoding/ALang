# Test: Dict map, filter, reduce
# Covers: map(func), filter(func), reduce(func), reduce(func, initial), chaining

# ===== map =====
function doubleVal(k, v) {
  return v * 2
}
d1 = {"a": 1, "b": 2, "c": 3}
r1 = d1.map(doubleVal)
<: r1.len       # 3
<: r1["a"]      # 2
<: r1["b"]      # 4
<: r1["c"]      # 6

function addPrefix(k, v) {
  return k + ": " + v
}
d2 = {"name": "Alice", "city": "NYC"}
r2 = d2.map(addPrefix)
<: r2.len       # 2

# ===== filter =====
function isEven(k, v) {
  return v % 2 == 0
}
d3 = {"a": 1, "b": 2, "c": 3, "d": 4}
r3 = d3.filter(isEven)
<: r3.len       # 2
<: r3["b"]      # 2
<: r3["d"]      # 4

function keyStartsWithA(k, v) {
  return k[0] == "a"
}
d4 = {"apple": 1, "banana": 2, "avocado": 3}
r4 = d4.filter(keyStartsWithA)
<: r4.len       # 2

# ===== reduce =====
function sumAll(acc, k, v) {
  return acc + v
}
d5 = {"a": 1, "b": 2, "c": 3}
<: d5.reduce(sumAll, 0)   # 6

<: d5.reduce(sumAll, 10)  # 16

function multiplyAll(acc, k, v) {
  return acc * v
}
d6 = {"a": 2, "b": 3, "c": 4}
<: d6.reduce(multiplyAll, 1)  # 24

# ===== map/filter chaining =====
function isPositive(k, v) {
  return v > 0
}
d7 = {"a": -1, "b": 2, "c": -3, "d": 4}
r5 = d7.filter(isPositive).map(doubleVal)
<: r5.len       # 2
<: r5["b"]      # 4
<: r5["d"]      # 8