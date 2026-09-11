# Test: Dict iteration
# Covers: for k : d.keys(), iterate d.items(), iterate d.values(), build dict in loop

# ===== iterate keys =====
d1 = {"a": 1, "b": 2, "c": 3}
totalKeys = 0
for k : d1.keys() {
  totalKeys = totalKeys + 1
}
assert(totalKeys == 3)

# ===== iterate values =====
totalVals = 0
for v : d1.values() {
  totalVals = totalVals + v
}
assert(totalVals == 6)

# ===== iterate items =====
d2 = {"x": 10, "y": 20}
resultKeys = ""
resultVals = 0
for pair : d2.items() {
  resultKeys = resultKeys + pair[0]
  resultVals = resultVals + pair[1]
}
assert(resultVals == 30)
assert(resultKeys.len == 2)

# ===== build dict in loop =====
d3 = {}
for i : [1, 2, 3, 4, 5] {
  d3.put(%"key_{i}", i * 10)
}
assert(d3.len == 5)
assert(d3["key_3"] == 30)