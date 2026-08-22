# Test json.stringify - SPEC 12.3.9
import json

# Dict to JSON string (default: pretty format with whitespace)
d = {"x": 1, "y": 2}
s = json.stringify(d)
assert(type(s).name == "str")
assert(s.len > 0)
# Should contain the keys and values
assert(s.contains("x"))
assert(s.contains("y"))
assert(s.contains("1"))
assert(s.contains("2"))

# Compact format (compact=true)
sCompact = json.stringify(d, true)
assert(type(sCompact).name == "str")
# Compact format should not have spaces after colons or commas
assert(!sCompact.contains(": "))
assert(!sCompact.contains(", "))

# Compact format via non-zero int (also enables compact per impl)
sCompact2 = json.stringify(d, 1)
assert(!sCompact2.contains(": "))

# Non-compact (default): has whitespace
sPretty = json.stringify(d, false)
assert(sPretty.contains(": ") || sPretty.contains("\n"))

# List to JSON
arr = [1, 2, 3]
sArr = json.stringify(arr, true)
assert(type(sArr).name == "str")
assert(sArr.contains("1"))
assert(sArr.contains("2"))
assert(sArr.contains("3"))

# Nested dict/list
nested = {"a": [1, 2], "b": {"c": 3}}
sNested = json.stringify(nested, true)
assert(sNested.contains("a"))
assert(sNested.contains("b"))
assert(sNested.contains("c"))

# Type mapping: bool
bools = {"t": true, "f": false}
sBools = json.stringify(bools, true)
assert(sBools.contains("true"))
assert(sBools.contains("false"))

# Type mapping: null/void
nulls = {"x": void}
sNulls = json.stringify(nulls, true)
assert(sNulls.contains("null"))

# Type mapping: int vs float
nums = {"i": 42, "f": 3.14}
sNums = json.stringify(nums, true)
assert(sNums.contains("42"))
assert(sNums.contains("3.14"))

# Negative numbers
negs = {"i": -42, "f": -3.14}
sNegs = json.stringify(negs, true)
assert(sNegs.contains("-42"))
assert(sNegs.contains("-3.14"))

# String escapes
esc = {"x": "hello\nworld"}
sEsc = json.stringify(esc, true)
assert(sEsc.contains("hello\\nworld") || sEsc.contains("hello\\nworld"))

# Empty dict
sEmpty = json.stringify({}, true)
assert(sEmpty.contains("{}"))

# Empty list
sEmptyArr = json.stringify([], true)
assert(sEmptyArr.contains("[]"))

# Type mismatch: no args returns empty string
r1 = json.stringify()
assert(r1 == "")

# Type mismatch: non-collection arg (string) - impl converts via SlotToCjsonItem
# For non-collection args, impl tries to convert (string -> JSON string literal)
s = json.stringify("hello", true)
assert(type(s).name == "str")
assert(s.len > 0)

# Type mismatch: int arg
i = json.stringify(42, true)
assert(type(i).name == "str")

# Type mismatch: void arg
v = json.stringify(void, true)
assert(type(v).name == "str")

print("test_json_stringify: PASS")
