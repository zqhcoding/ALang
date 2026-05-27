# Test: Dict subscript access and store
# Covers: d["key"], d[var], d[1] (int key), d["key"] = value, store with variable key

# ===== load subscript =====
d = {"a": 1, "b": 2, "c": 3}
<: d["a"]       # 1
<: d["b"]       # 2
<: d["c"]       # 3

# ===== load with variable key =====
key = "b"
<: d[key]       # 2

# ===== int key subscript =====
d2 = {1: "one", 2: "two"}
<: d2[1]        # "one"
<: d2[2]        # "two"

# ===== store subscript =====
d3 = {"x": 10}
d3["y"] = 20
<: d3.len       # 2
<: d3["y"]      # 20

# ===== store overwrites existing key =====
d3["x"] = 100
<: d3["x"]      # 100

# ===== store with variable key =====
k = "z"
d3[k] = 300
<: d3.len       # 3
<: d3[k]        # 300