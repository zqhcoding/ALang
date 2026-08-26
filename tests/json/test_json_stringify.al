# Test json.stringify - SPEC 12.3.10
# Updated to new SPEC API: stringify(value, indent=void, sortKeys=false)
# Default output is COMPACT; indent=N pretty-prints with N spaces per level.
# Dict key order is unspecified (hash order) - order-sensitive assertions use
# sortKeys=true or round-trip comparison.
import json

d = {"x": 1, "y": 2}

# Default: compact single line, no spaces after ':' or ','
s = json.stringify(d)
assert(type(s).name == "str")
assert(s.contains("x"))
assert(s.contains("y"))
assert(!s.contains(": "))
assert(!s.contains(", "))

# indent=0 stays compact
sCompact = json.stringify(d, 0)
assert(!sCompact.contains(": "))

# indent=N produces newlines and N-space indentation
sPretty = json.stringify(d, 4)
assert(sPretty.contains("\n"))
assert(sPretty.contains(": "))
assert(sPretty.contains("    \"x\""), "indent should use 4 spaces")

# sortKeys=true orders keys deterministically (compact)
data = {"b": 1, "a": 2, "c": 3}
sorted = json.stringify(data, 0, true)
assert(sorted == '{"a":2,"b":1,"c":3}', "sortKeys should sort, got: " + sorted)

# sortKeys with indent
sortedPretty = json.stringify(data, 2, true)
lines = sortedPretty.split("\n")
assert(lines.len >= 5, "pretty output should span multiple lines")
assert(lines[1].contains("\"a\""))
assert(lines[2].contains("\"b\""))

# List to JSON (order preserved)
arr = [1, 2, 3]
sArr = json.stringify(arr)
assert(sArr == "[1,2,3]")

# Nested dict/list round-trip preserves values regardless of key order
nested = {"a": [1, 2], "b": {"c": 3}}
back = json.parse(json.stringify(nested))
assert(back.a[0] == 1)
assert(back.a[1] == 2)
assert(back.b.c == 3)

# Type mapping: bool / null / float
bools = {"t": true, "f": false}
sBools = json.stringify(bools, 0, true)
assert(sBools.contains("true"))
assert(sBools.contains("false"))
assert(json.stringify(void) == "null")
assert(json.stringify(3.14) == "3.14000000000000012" || json.stringify(3.14).startsWith("3.14"))

# Scalars stringify directly
assert(json.stringify(42) == "42")
assert(json.stringify("hi") == "\"hi\"")

print("test_json_stringify: PASS")
