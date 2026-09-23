#!al
# Guard: typed catch must match thrown container values and thrown class
# instances (SPEC 18.1.5 rule 2: match = type(e) is the declared class).
#
# Current behavior: the VM type check compares GetSlotTypeStr(slot), which
# reports "object" for every SlotObject (list, dict, set and class instances
# are all SlotObject-backed), so `catch e : list` / `catch e : dict` /
# `catch e : set` / `catch e : <ClassName>` never match and the exception
# falls through to the next (bare) handler. Scalar value types (str, int,
# float, bool, bytes) match correctly.
#
# Expected after fix: every assert below passes.

# -- 1. thrown list caught by `catch e : list`
r1 = ""
try {
  throw [1, 2, 3]
} catch e : list {
  r1 = "list-filter"
} catch e {
  r1 = %"missed:{type(e).name}"
}
assert(r1 == "list-filter", %"catch e : list must match a thrown list, got {r1}")

# -- 2. thrown dict caught by `catch e : dict`
d = {}
d["k"] = 1
r2 = ""
try {
  throw d
} catch e : dict {
  r2 = "dict-filter"
} catch e {
  r2 = %"missed:{type(e).name}"
}
assert(r2 == "dict-filter", %"catch e : dict must match a thrown dict, got {r2}")

# -- 3. thrown set caught by `catch e : set`
s = set()
s.add(1)
r3 = ""
try {
  throw s
} catch e : set {
  r3 = "set-filter"
} catch e {
  r3 = %"missed:{type(e).name}"
}
assert(r3 == "set-filter", %"catch e : set must match a thrown set, got {r3}")

# -- 4. thrown class instance caught by its own class filter
class Plain {
  function M() {
    return 1
  }
}
r4 = ""
try {
  throw Plain()
} catch e : Plain {
  r4 = "class-filter"
} catch e {
  r4 = %"missed:{type(e).name}"
}
assert(r4 == "class-filter", %"catch e : Plain must match a thrown Plain, got {r4}")

<: "PASS: typed catch container/class filters"
