# Test: Dict creation and literal syntax
# Covers: {}, {"k": v}, dict() call, variable keys/values, expression keys

# ===== empty dict =====
d1 = {}
assert(d1.len == 0)
assert(d1.empty() == true)

# ===== dict literal with entries =====
d2 = {"a": 1}
assert(d2.len == 1)
assert(d2["a"] == 1)

d3 = {"x": 10, "y": 20, "z": 30}
assert(d3.len == 3)

# ===== dict() intrinsic call =====
d4 = dict("hello", 42, "world", 99)
assert(d4.len == 2)
assert(d4["hello"] == 42)

d5 = dict()
assert(d5.len == 0)

# ===== variable keys and values =====
k = "dynamic_key"
v = 100
d6 = {k: v}
assert(d6.len == 1)
assert(d6[k] == 100)

# ===== expression keys and values =====
d7 = {"key_" + "1": 1 + 2}
assert(d7.len == 1)
assert(d7["key_1"] == 3)

# ===== int keys (converted to string) =====
d8 = {1: "one", 2: "two"}
assert(d8.len == 2)
assert(d8[1] == "one")

# ===== nested dict =====
d9 = {"inner": {"a": 1, "b": 2}}
assert(d9.len == 1)
assert(d9["inner"].len == 2)

# ===== dict returned from function =====
function MakeDict() {
  return {"result": 42}
}
d10 = MakeDict()
assert(d10.len == 1)
assert(d10["result"] == 42)