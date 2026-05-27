# Test: Dict heterogeneous key types and type preservation
# Covers: int, float, bool, string, mixed-type keys, class object keys,
#         subscript, get, contains, pop, keys(), items() type preservation

# ===== int keys =====
d1 = {1: "one", 2: "two", 3: "three"}
assert(d1.len == 3)
assert(d1[1] == "one")
assert(d1[2] == "two")
assert(d1[3] == "three")
assert(d1.contains(1) == true)
assert(d1.contains("1") == false)  # string "1" is a different key
assert(d1.get(1) == "one")
# assert(d1.get("1") == false)  # get with missing key returns void, cannot compare void with bool or string

# ===== float keys =====
d2 = {1.5: "a", 2.5: "b", 3.5: "c"}
assert(d2.len == 3)
assert(d2[1.5] == "a")
assert(d2.contains(1.5) == true)
assert(d2.contains(1) == false)  # int 1 != float 1.0
assert(d2.get(2.5) == "b")

# ===== bool keys =====
d3 = {true: "yes", false: "no"}
assert(d3.len == 2)
assert(d3[true] == "yes")
assert(d3[false] == "no")
assert(d3.contains(true) == true)
assert(d3.contains(false) == true)
assert(d3.contains(1) == false)  # int 1 != bool true
assert(d3.get(true) == "yes")

# ===== mixed-type keys in same dict =====
d4 = {"name": "alice", 1: "int_value", 2.5: "float_value", true: "bool_value"}
assert(d4.len == 4)
assert(d4["name"] == "alice")
assert(d4[1] == "int_value")
assert(d4[2.5] == "float_value")
assert(d4[true] == "bool_value")
assert(d4.contains("name") == true)
assert(d4.contains(1) == true)
assert(d4.contains(2.5) == true)
assert(d4.contains(true) == true)
assert(d4.contains("1") == false)  # string "1" distinct from int 1

# ===== pop preserves key type =====
d5 = {1: "one", "a": "alpha", 2.5: "mid", true: "yes"}
v1 = d5.pop(1)
assert(v1 == "one")
assert(d5.len == 3)
v2 = d5.pop("a")
assert(v2 == "alpha")
v3 = d5.pop(2.5)
assert(v3 == "mid")
v4 = d5.pop(true)
assert(v4 == "yes")
assert(d5.len == 0)

# ===== pop with default for missing key =====
d6 = {1: "one"}
v5 = d6.pop(2, "default")
assert(v5 == "default")

# ===== keys() returns original types =====
d7 = {"str_key": 10, 1: 20, 2.5: 30, true: 40}
k = d7.keys()
assert(k.len == 4)
# Verify keys are usable as lookup keys (type preserved)
for key : k {
  assert(d7.contains(key) == true)
}

# ===== items() preserves key types =====
d8 = {"x": 100, 1: 200}
items = d8.items()
assert(items.len == 2)
for pair : items {
  assert(d8.contains(pair[0]) == true)
  assert(d8[pair[0]] == pair[1])
}

# ===== store subscript with different key types =====
d9 = {}
d9["hello"] = 1
d9[42] = 2
d9[3.14] = 3
d9[true] = 4
assert(d9.len == 4)
assert(d9["hello"] == 1)
assert(d9[42] == 2)
assert(d9[3.14] == 3)
assert(d9[true] == 4)

# ===== put with different key types =====
d10 = {}
d10.put("a", 1)
d10.put(1, "one")
d10.put(2.5, "two_point_five")
d10.put(true, "truth")
assert(d10.len == 4)
assert(d10.contains("a") == true)
assert(d10.contains(1) == true)
assert(d10.contains(2.5) == true)
assert(d10.contains(true) == true)

# ===== remove with different key types =====
d11 = {"a": 1, 1: "one", true: "yes"}
d11.remove(1)
assert(d11.len == 2)
assert(d11.contains(1) == false)
assert(d11.contains("a") == true)
d11.remove(true)
assert(d11.len == 1)
assert(d11.contains(true) == false)

# ===== slice with int/bool keys =====
d12 = {"a": 1, "b": 2, 1: 3, 2.5: 4, true: 5}
d13 = d12.slice(["a", 1])
assert(d13.len == 2)
assert(d13.contains("a") == true)
assert(d13.contains(1) == true)

# ===== dict intrinsic with mixed-type keys =====
d14 = dict("key1", 100, 1, 200, true, 300)
assert(d14.len == 3)
assert(d14["key1"] == 100)
assert(d14[1] == 200)
assert(d14[true] == 300)

# ===== class object as dict key =====
class Point {
  x = 0
  y = 0
}
p1 = Point()
p1.x = 1
p1.y = 2
p2 = Point()
p2.x = 3
p2.y = 4
d15 = {}
d15[p1] = "first"
d15[p2] = "second"
assert(d15.len == 2)
assert(d15[p1] == "first")
assert(d15[p2] == "second")
assert(d15.contains(p1) == true)
assert(d15.contains(p2) == true)

# ===== float key precision (1.0 vs 1) =====
d16 = {1.0: "float_one"}
assert(d16.contains(1.0) == true)
assert(d16.contains(1) == false)  # int 1 != float 1.0

# ===== bool true vs int 1 are distinct =====
d17 = {true: "bool_true", 1: "int_one"}
assert(d17.len == 2)
assert(d17[true] == "bool_true")
assert(d17[1] == "int_one")

# ===== join with mixed-type keys =====
d18 = {"a": 1, 2: "two"}
j = d18.join(",")
assert(j.len > 0)

# ===== to_string with mixed-type keys =====
d19 = {1: "one", "a": 2}
s = d19.to_string()
assert(s.len > 0)