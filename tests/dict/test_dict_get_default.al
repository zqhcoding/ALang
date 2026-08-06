# Test: dict.get(key, default) and dict.contains() with the default-argument
# fast path (InstCallMethodImm). Regression coverage for the VM bug where
# get(key, default) returned the default value even when the key existed, and
# contains(key) looked up the last argument instead of the key.

# ===== get(key) single arg =====
d1 = {"a": "hello", "b": 42}
assert(d1.get("a") == "hello")
assert(d1.get("b") == 42)

# ===== get(key, default) — key EXISTS: must return the stored value =====
d2 = {"a": "hello", "b": 42, "c": [1, 2, 3], "d": {"k": "v"}}
assert(d2.get("a", "fallback") == "hello")
assert(d2.get("b", -1) == 42)
cVal = d2.get("c", [])
assert(cVal.len == 3 && cVal[0] == 1 && cVal[2] == 3)
dVal = d2.get("d", {})
assert(dVal.get("k") == "v")

# ===== get(key, default) — key MISSING: must return the default =====
d3 = {"a": 1}
assert(d3.get("missing", "def") == "def")
assert(d3.get("nope", -1) == -1)
assert(d3.get("none", void) == void)

# ===== variable keys and defaults =====
d4 = {"k1": "v1", "k2": "v2"}
k = "k1"
defv = "DD"
assert(d4.get(k, defv) == "v1")
assert(d4.get("k3", defv) == "DD")

# ===== get on empty dict =====
d5 = {}
assert(d5.get("x", "empty-def") == "empty-def")

# ===== int-keyed dict =====
d6 = {1: "one", 2: "two"}
assert(d6.get(1, "default") == "one")
assert(d6.get(3, "default") == "default")

# ===== contains with the key as the only argument =====
d7 = {"x": 10, "y": 20}
assert(d7.contains("x") == true)
assert(d7.contains("z") == false)
assert(d7.has("y") == true)

# ===== contains with default arg present (regression for arg-index bug) =====
d8 = {"x": 10}
assert(d8.contains("x", true) == true)
assert(d8.contains("z", true) == false)

# ===== string default via get on string values =====
d9 = {"msg": "hello world"}
assert(d9.get("msg", "") == "hello world")
assert(d9.get("nokey", "") == "")

<: "All dict get/contains default-arg tests passed\n"
