# Test: Dict iteration
# Covers: for k : d.keys(), iterate d.items(), iterate d.values(), build dict in loop

# ===== iterate keys =====
d1 = {"a": 1, "b": 2, "c": 3}
total_keys = 0
for k : d1.keys() {
  total_keys = total_keys + 1
}
assert(total_keys == 3)

# ===== iterate values =====
total_vals = 0
for v : d1.values() {
  total_vals = total_vals + v
}
assert(total_vals == 6)

# ===== iterate items =====
d2 = {"x": 10, "y": 20}
result_keys = ""
result_vals = 0
for pair : d2.items() {
  result_keys = result_keys + pair[0]
  result_vals = result_vals + pair[1]
}
assert(result_vals == 30)
assert(result_keys.len == 2)

# ===== build dict in loop =====
d3 = {}
for i : [1, 2, 3, 4, 5] {
  d3.put("key_" + i, i * 10)
}
assert(d3.len == 5)
assert(d3["key_3"] == 30)