# Test: Dict methods (all 18)
# Covers: put, insert, pop, pop(key,default), remove, clear, merge,
#         contains, has, get, get(key,default), keys, values, items,
#         empty, copy, slice, join, to_string, chaining

# ===== put / insert =====
d1 = {"a": 1}
d1.put("b", 2)
assert(d1.len == 2)
assert(d1["b"] == 2)

d2 = {"x": 10}
d2.insert("y", 20)
assert(d2.len == 2)
assert(d2["y"] == 20)

# put overwrites existing key
d1.put("a", 100)
assert(d1["a"] == 100)

# ===== pop =====
d3 = {"a": 1, "b": 2, "c": 3}
x = d3.pop("b")
assert(x == 2)
assert(d3.len == 2)

# pop with default value (key not found)
d4 = {"a": 1}
y = d4.pop("z", 99)
assert(y == 99)
assert(d4.len == 1)

# ===== remove =====
d5 = {"a": 1, "b": 2}
d5.remove("a")
assert(d5.len == 1)
assert(d5.contains("a") == false)

# ===== clear =====
d6 = {"a": 1, "b": 2}
d6.clear()
assert(d6.len == 0)
assert(d6.empty() == true)

# ===== merge =====
d7 = {"a": 1}
d7.merge({"b": 2, "a": 10})
assert(d7.len == 2)
assert(d7["a"] == 10)
assert(d7["b"] == 2)

# ===== contains / has =====
d8 = {"x": 10, "y": 20}
assert(d8.contains("x") == true)
assert(d8.contains("z") == false)
assert(d8.has("y") == true)
assert(d8.has("missing") == false)

# ===== get =====
d9 = {"a": 1, "b": 2}
assert(d9.get("a") == 1)
assert(d9.get("z", 99) == 99)

# ===== keys =====
d10 = {"a": 1, "b": 2, "c": 3}
k = d10.keys()
assert(k.len == 3)

# ===== values =====
v = d10.values()
assert(v.len == 3)

# ===== items =====
i = d10.items()
assert(i.len == 3)

# ===== empty =====
d11 = {}
assert(d11.empty() == true)

d12 = {"a": 1}
assert(d12.empty() == false)

# ===== copy =====
d13 = {"a": 1, "b": 2}
d14 = d13.copy()
assert(d14.len == 2)
d14["c"] = 3
assert(d13.len == 2)  # original unchanged

# ===== slice =====
d15 = {"a": 1, "b": 2, "c": 3, "d": 4}
d16 = d15.slice(["a", "c"])
assert(d16.len == 2)
assert(d16["a"] == 1)
assert(d16["c"] == 3)

# ===== join =====
d17 = {"x": 10, "y": 20}
assert(d17.join(",").len > 0)

# ===== to_string =====
d18 = {"a": 1}
assert(d18.to_string().len > 0)

# ===== chaining =====
d19 = {"a": 1}
d19.put("b", 2).put("c", 3)
assert(d19.len == 3)