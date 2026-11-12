# SPEC §12.3.10: json edge cases - nested, escape, type mapping, round-trip
import json

# Test 1: nested dict/list serialization
data = {"a": [1, 2, {"b": "text"}], "c": {"d": [true, false, void]}}
text = json.stringify(data)
restored = json.parse(text)
assert(restored.a[0] == 1)
assert(restored.a[2].b == "text")
assert(restored.c.d[0] == true)
assert(restored.c.d[2] == void)  # null maps to void

# Test 2: string escape sequences
data = {"msg": "hello\\nworld\\ttab"}
text = json.stringify(data)
restored = json.parse(text)
assert(restored.msg.contains("hello"), "escaped string should parse back correctly")
assert(restored.msg.contains("world"))

# Test 3: unicode in JSON strings
data = {"name": "中文测试"}
text = json.stringify(data)
restored = json.parse(text)
assert(restored.name == "中文测试", "unicode should round-trip, got: " + restored.name)

# Test 4: number type mapping - integer stays int
assert(type(json.parse("42")).name == "int")
assert(type(json.parse("0")).name == "int")
assert(type(json.parse("-100")).name == "int")

# Test 5: number type mapping - number literals with a fraction or exponent
# stay float (type-faithful round-trip); only pure-integer literals become
# int (integer-valued or not).
assert(type(json.parse("3.14")).name == "float")
assert(type(json.parse("1e10")).name == "float")
assert(type(json.parse("1.0")).name == "float")
assert(type(json.parse("-0.5")).name == "float")

# Test 6: int64-range integers stay int (threshold is the int64 boundary now)
big = json.parse("999999999999999")  # 15 nines
assert(type(big).name == "int", "int64-range integers should stay int, got: " + type(big).name)

# Test 7: beyond-2^53 integers are exact ints; beyond int64 becomes float
big = json.parse("9007199254740993")
assert(big == 9007199254740993 && type(big).name == "int", "beyond-2^53 int64 literals round-trip exactly")
big = json.parse("10000000000000000000000")  # 1e22, beyond int64
assert(type(big).name == "float", "integers beyond int64 should become float")

# Test 8: boolean mapping
assert(json.parse("true") == true)
assert(json.parse("false") == false)
assert(type(json.parse("true")).name == "bool")

# Test 9: null maps to void
result = json.parse("null")
assert(type(result).name == "void")

# Test 10: empty containers
assert(json.parse("[]").len == 0)
assert(json.parse("{}").len == 0)

# Test 11: stringify empty list
assert(json.stringify([]) == "[]")

# Test 12: stringify with int keys in dict (coerced to string)
data = {1: "a", 2: "b"}
text = json.stringify(data)
restored = json.parse(text)
# int keys become string keys in JSON
assert(restored["1"] == "a" || restored[1] == "a")  # depends on parse behavior

# Test 13: loads/dumps aliases
assert(json.loads("42") == 42)
assert(json.dumps({"x": 1}) == json.stringify({"x": 1}))

# Test 14: stringify set as array
s = set(1, 2, 3)
text = json.stringify(s)
restored = json.parse(text)
assert(type(restored).name == "list")  # set serializes as array
assert(restored.len == 3)

# Test 15: stringify void as null
assert(json.stringify(void) == "null")

# Test 16: stringify bool
assert(json.stringify(true) == "true")
assert(json.stringify(false) == "false")

# Test 17: parse empty string throws (not return void)
try {
  json.parse("")
  assert(false, "parse('') should throw JSONDecodeError")
} catch e : JSONDecodeError {
  # expected
} catch e {
  assert(false, "should throw JSONDecodeError, got: " + type(e).name)
}

print("test_json_edge_cases: all tests passed")
