# Test: Dict methods (all 18)
# Covers: put, insert, pop, pop(key,default), remove, clear, merge,
#         contains, has, get, get(key,default), keys, values, items,
#         empty, copy, slice, join, to_string, chaining

# ===== put / insert =====
d1 = {"a": 1}
d1.put("b", 2)
<: d1.len       # 2
<: d1["b"]      # 2

d2 = {"x": 10}
d2.insert("y", 20)
<: d2.len       # 2
<: d2["y"]      # 20

# put overwrites existing key
d1.put("a", 100)
<: d1["a"]      # 100

# ===== pop =====
d3 = {"a": 1, "b": 2, "c": 3}
x = d3.pop("b")
<: x            # 2
<: d3.len       # 2

# pop with default value (key not found)
d4 = {"a": 1}
y = d4.pop("z", 99)
<: y            # 99
<: d4.len       # 1

# ===== remove =====
d5 = {"a": 1, "b": 2}
d5.remove("a")
<: d5.len       # 1
<: d5.contains("a") # false

# ===== clear =====
d6 = {"a": 1, "b": 2}
d6.clear()
<: d6.len       # 0
<: d6.empty()   # true

# ===== merge =====
d7 = {"a": 1}
d7.merge({"b": 2, "a": 10})
<: d7.len       # 2
<: d7["a"]      # 10
<: d7["b"]      # 2

# ===== contains / has =====
d8 = {"x": 10, "y": 20}
<: d8.contains("x")  # true
<: d8.contains("z")  # false
<: d8.has("y")       # true
<: d8.has("missing") # false

# ===== get =====
d9 = {"a": 1, "b": 2}
<: d9.get("a")       # 1
<: d9.get("z")       # void (no output)
<: d9.get("z", 99)   # 99

# ===== keys =====
d10 = {"a": 1, "b": 2, "c": 3}
k = d10.keys()
<: k.len        # 3

# ===== values =====
v = d10.values()
<: v.len        # 3

# ===== items =====
i = d10.items()
<: i.len        # 3

# ===== empty =====
d11 = {}
<: d11.empty()  # true

d12 = {"a": 1}
<: d12.empty()  # false

# ===== copy =====
d13 = {"a": 1, "b": 2}
d14 = d13.copy()
<: d14.len      # 2
d14["c"] = 3
<: d13.len      # 2  (original unchanged)

# ===== slice =====
d15 = {"a": 1, "b": 2, "c": 3, "d": 4}
d16 = d15.slice(["a", "c"])
<: d16.len      # 2
<: d16["a"]     # 1
<: d16["c"]     # 3

# ===== join =====
d17 = {"x": 10, "y": 20}
<: d17.join(",")    # keys joined (x,y or y,x depending on hash order)

# ===== to_string =====
d18 = {"a": 1}
<: d18.to_string()  # {a: 1}

# ===== chaining =====
d19 = {"a": 1}
d19.put("b", 2).put("c", 3)
<: d19.len      # 3