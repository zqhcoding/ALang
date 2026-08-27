# SPEC §12.3.10: json.parse throws JSONDecodeError; jsonc flag; stringify indent; empty dict fix
import json

# Test 1: parse invalid JSON throws JSONDecodeError (was returning void)
try {
  json.parse("{invalid json")
  assert(false, "should throw JSONDecodeError")
} catch e : JSONDecodeError {
  # SPEC says error has .position .line .col .doc fields
  assert(e.position >= 0)
  assert(e.doc != "")
} catch e {
  assert(false, "should throw JSONDecodeError, got: " + type(e).name)
}

# Test 2: parse trailing comma with jsonc=false throws
try {
  json.parse('{"a": 1,}', jsonc=false)
  assert(false, "jsonc=false should reject trailing comma")
} catch e : JSONDecodeError {
  # expected
} catch e {
  assert(false, "should throw JSONDecodeError, got: " + type(e).name)
}

# Test 3: parse trailing comma with default jsonc=true succeeds
data = json.parse('{"a": 1,}')
assert(data.a == 1)

# Test 4: parse comments with default jsonc=true
data = json.parse('// comment\n{"a": 1}')
assert(data.a == 1)

# Test 4b: parse comments rejected when jsonc=false
try {
  json.parse('// comment\n{"a": 1}', jsonc=false)
  assert(false, "jsonc=false should reject comments")
} catch e : JSONDecodeError {
  # expected
} catch e {
  assert(false, "should throw JSONDecodeError, got: " + type(e).name)
}

# Test 5: NaN always rejected
try {
  json.parse("NaN")
  assert(false, "NaN should be rejected")
} catch e : JSONDecodeError {
  # expected
} catch e {
  assert(false, "should throw JSONDecodeError, got: " + type(e).name)
}

# Test 6: stringify empty dict returns "{}" (fix bug: was returning "[]")
result = json.stringify({})
assert(result == "{}", "empty dict should serialize to '{}', got: " + result)

# Test 7: stringify with indent
obj = {"x": 1, "y": 2}
compact = json.stringify(obj)
# Dict key order is unspecified; assert shape via round-trip and check the
# sorted variant for the exact string.
assert(json.parse(compact).x == 1)
sortedCompact = json.stringify(obj, 0, true)
assert(sortedCompact == '{"x":1,"y":2}', "sortKeys compact should be exact, got: " + sortedCompact)

# Test 8: stringify with sortKeys
data = {"b": 1, "a": 2, "c": 3}
sorted = json.stringify(data, void, true)
assert(sorted == '{"a":2,"b":1,"c":3}', "sortKeys should sort, got: " + sorted)

# Test 9: round-trip
original = {"name": "Alice", "age": 30, "tags": ["a", "b"]}
restored = json.parse(json.stringify(original))
assert(restored.name == "Alice")
assert(restored.age == 30)
assert(restored.tags[0] == "a")

# Test 10: parse type mismatch throws TypeError
try {
  json.parse(42)
  assert(false, "json.parse(42) should throw TypeError")
} catch e : TypeError {
  # expected
} catch e {
  assert(false, "should throw TypeError, got: " + type(e).name)
}

# Test 11: parse top-level scalar
assert(json.parse("42") == 42)
assert(json.parse("3.14") == 3.14)
assert(json.parse("true") == true)
assert(type(json.parse("null")).name == "void")
assert(json.parse('"hello"') == "hello")

print("test_json_strict_throws: all tests passed")
