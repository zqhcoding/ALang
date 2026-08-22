# Test json.parse - SPEC 12.3.9
import json

# Object (returns dict)
d = json.parse('{"name": "Alice", "age": 30}')
assert(type(d).name == "dict")
assert(d["name"] == "Alice")
assert(d["age"] == 30)

# Array (returns list)
arr = json.parse('[1, 2, 3]')
assert(type(arr).name == "list")
assert(arr.len == 3)
assert(arr[0] == 1)
assert(arr[1] == 2)
assert(arr[2] == 3)

# Nested object
nested = json.parse('{"person": {"name": "Bob"}, "scores": [95, 88, 92]}')
assert(nested["person"]["name"] == "Bob")
assert(nested["scores"][0] == 95)
assert(nested["scores"][2] == 92)

# Empty object
empty = json.parse('{}')
assert(type(empty).name == "dict")
assert(empty.len == 0)

# Empty array
emptyArr = json.parse('[]')
assert(type(emptyArr).name == "list")
assert(emptyArr.len == 0)

# Type mapping: bool
b = json.parse('{"t": true, "f": false}')
assert(b["t"] == true)
assert(b["f"] == false)

# Type mapping: null -> void
n = json.parse('{"x": null}')
assert(n["x"] == void)

# Type mapping: integer -> int
i = json.parse('{"x": 42}')
assert(type(i["x"]).name == "int")
assert(i["x"] == 42)

# Type mapping: float -> float
f = json.parse('{"x": 3.14}')
assert(type(f["x"]).name == "float")
assert(f["x"] == 3.14)

# Negative numbers
neg = json.parse('{"x": -42, "y": -3.14}')
assert(neg["x"] == -42)
assert(neg["y"] == -3.14)

# String escapes
esc = json.parse('{"x": "hello\\nworld"}')
assert(esc["x"] == "hello\nworld")

esc2 = json.parse('{"x": "tab\\there"}')
assert(esc2["x"] == "tab\there")

# Unicode escapes (\uXXXX)
u = json.parse('{"x": "\\u4e2d\\u6587"}')
assert(u["x"] == "中文")

# Mixed array
mixed = json.parse('[1, "two", 3.14, true, false, null]')
assert(mixed[0] == 1)
assert(mixed[1] == "two")
assert(mixed[2] == 3.14)
assert(mixed[3] == true)
assert(mixed[4] == false)
assert(mixed[5] == void)

# Parse failure: empty string returns void
r1 = json.parse("")
assert(r1 == void)

# Parse failure: malformed JSON returns void (no throw)
r2 = json.parse("not json")
assert(r2 == void)

# Parse failure: unclosed object
r3 = json.parse('{"x": 1')
assert(r3 == void)

# Parse failure: unclosed array
r4 = json.parse('[1, 2, 3')
assert(r4 == void)

# Parse failure: trailing comma (cJSON is lenient — may parse anyway, just verify no crash)
r5 = json.parse('{"x": 1, "y": 2,}')
# Either dict or void is acceptable (impl-dependent)
assert(r5 == void || type(r5).name == "dict")

# Type mismatch: non-string arg returns void
r6 = json.parse(42)
assert(r6 == void)
r7 = json.parse(void)
assert(r7 == void)
r8 = json.parse(true)
assert(r8 == void)

# Wrong arg count returns void
r9 = json.parse()
assert(r9 == void)

print("test_json_parse: PASS")
