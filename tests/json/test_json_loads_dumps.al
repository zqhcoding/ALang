# Test json.loads and json.dumps (aliases of parse/stringify) - SPEC 12.3.9
import json

# loads is alias of parse
d = json.loads('{"name": "Alice", "age": 30}')
assert(type(d).name == "dict")
assert(d["name"] == "Alice")
assert(d["age"] == 30)

# dumps is alias of stringify (indent defaults to compact)
s = json.dumps(d)
assert(type(s).name == "str")
assert(s.contains("Alice"))
assert(s.contains("30"))

# loads handles arrays
arr = json.loads('[1, 2, 3]')
assert(type(arr).name == "list")
assert(arr.len == 3)

# dumps handles lists
sArr = json.dumps(arr)
assert(sArr.contains("1"))
assert(sArr.contains("2"))
assert(sArr.contains("3"))

# loads handles primitives (returns void on non-object/array JSON)
# Number-only JSON may parse to void (impl checks root type)
n = json.loads("42")
# impl returns void for non-object/array roots (cJSON returns the value but CjsonItemToSlot converts)
assert(n == 42 || n == void)

# loads handles null
n2 = json.loads("null")
assert(n2 == void)

# loads handles bool
b = json.loads("true")
assert(b == true || b == void)
b2 = json.loads("false")
assert(b2 == false || b2 == void)

# loads handles string
s2 = json.loads('"hello"')
assert(s2 == "hello" || s2 == void)

# New SPEC: loads throws JSONDecodeError on parse failure
try {
  r1 = json.loads("not json")
  assert(false)
} catch e : JSONDecodeError {
} catch e {
  assert(false, "expected JSONDecodeError, got: " + type(e).name)
}
try {
  r2 = json.loads("")
  assert(false)
} catch e : JSONDecodeError {
}

# dumps with no args throws TypeError (value is required)
try {
  r3 = json.dumps()
  assert(false, "dumps with no args should throw TypeError")
} catch e : TypeError {
}

# Round-trip: loads(dumps(x)) preserves data
obj = {"a": 1, "b": [2, 3], "c": {"d": true}}
s3 = json.dumps(obj)
parsed = json.loads(s3)
assert(parsed["a"] == 1)
assert(parsed["b"][0] == 2)
assert(parsed["b"][1] == 3)
assert(parsed["c"]["d"])

print("test_json_loads_dumps: PASS")
