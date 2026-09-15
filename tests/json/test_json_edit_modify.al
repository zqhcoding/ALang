# Tests for json.modify: set / add / remove with comment and format preservation.
import json

# ---------- Test 1: set scalar in place keeps whitespace and trailing comment ----------
t = '{\n  "model": "gpt4", // old model\n  "n": 1\n}'
r = json.modify(t, [{"op": "set", "path": ["model"], "value": "claude"}])
assert(r == '{\n  "model": "claude", // old model\n  "n": 1\n}', "scalar set keeps surroundings, got: " + r)
assert(json.parse(r).model == "claude", "scalar set semantics")

# ---------- Test 2: set nested scalar ----------
t = '{"a": {"b": 1}}'
r = json.modify(t, [{"op": "set", "path": ["a", "b"], "value": 2}])
assert(r == '{"a": {"b": 2}}', "nested scalar set, got: " + r)

# ---------- Test 3: set container re-renders with the document indent unit ----------
t = '{\n  "keep": 1,\n  "opts": {\n    "old": true\n  }\n}'
r = json.modify(t, [{"op": "set", "path": ["opts"], "value": {"x": 10, "y": 20}}])
assert(r == '{\n  "keep": 1,\n  "opts": {\n    "x": 10,\n    "y": 20\n  }\n}', "container set re-render, got: " + r)
assert(json.parse(r).opts.x == 10, "container set semantics")

# set container to an empty object renders inline
t = '{\n  "opts": {\n    "old": true\n  }\n}'
r = json.modify(t, [{"op": "set", "path": ["opts"], "value": {}}])
assert(r == '{\n  "opts": {}\n}', "container set to empty, got: " + r)

# ---------- Test 4: set scalar path with array / object value ----------
t = '{"a": 1, "b": 2}'
r = json.modify(t, [{"op": "set", "path": ["a"], "value": [1, 2]}])
assert(r == '{"a": [1,2], "b": 2}', "compact array value set, got: " + r)

# the replaced scalar token was on a single line -> the array stays inline
t = '{\n  "a": 1\n}'
r = json.modify(t, [{"op": "set", "path": ["a"], "value": [1, 2]}])
assert(r == '{\n  "a": [1, 2]\n}', "inline array value set, got: " + r)

# ---------- Test 5: add to object with members ----------
t = '{\n  "a": 1\n}'
r = json.modify(t, [{"op": "add", "path": [], "key": "b", "value": 2}])
assert(r == '{\n  "a": 1,\n  "b": 2\n}', "add appends after last member, got: " + r)

# existing trailing comma is reused as the separator
t = '{\n  "a": 1,\n}'
r = json.modify(t, [{"op": "add", "path": [], "key": "b", "value": 2}])
assert(r == '{\n  "a": 1,\n  "b": 2\n}', "add reuses trailing comma, got: " + r)

# add into an empty inline container keeps the container on one line
t = '{\n  "a": 1,\n  "empty": {}\n}'
r = json.modify(t, [{"op": "add", "path": ["empty"], "key": "x", "value": 5}])
assert(r == '{\n  "a": 1,\n  "empty": {"x": 5}\n}', "add into empty inline container, got: " + r)

# add into an empty multi-line container expands on its own lines
t = '{\n  "a": 1,\n  "empty": {\n  }\n}'
r = json.modify(t, [{"op": "add", "path": ["empty"], "key": "x", "value": 5}])
assert(r == '{\n  "a": 1,\n  "empty": {\n    "x": 5\n  }\n}', "add into empty multi-line container, got: " + r)

# add into a compact document (compact style: no space after the colon)
t = '{}'
r = json.modify(t, [{"op": "add", "path": [], "key": "a", "value": 1}])
assert(r == '{"a":1}', "add into compact empty object, got: " + r)

# ---------- Test 6: add to arrays ----------
t = '[\n  1,\n  2\n]'
r = json.modify(t, [{"op": "add", "path": [], "value": 3}])
assert(r == '[\n  1,\n  2,\n  3\n]', "add to array, got: " + r)

t = '[\n  1,\n]'
r = json.modify(t, [{"op": "add", "path": [], "value": 2}])
assert(r == '[\n  1,\n  2\n]', "add to array with trailing comma, got: " + r)

# nested path add keeps the inline array layout
t = '{\n  "list": [1]\n}'
r = json.modify(t, [{"op": "add", "path": ["list"], "value": {"n": 2}}])
assert(r == '{\n  "list": [1, {"n": 2}]\n}', "add into inline nested array, got: " + r)

# nested path add into a multi-line array uses newline indentation
t = '{\n  "list": [\n    1\n  ]\n}'
r = json.modify(t, [{"op": "add", "path": ["list"], "value": {"n": 2}}])
assert(r == '{\n  "list": [\n    1,\n    {\n      "n": 2\n    }\n  ]\n}', "add into multi-line array, got: " + r)

# ---------- Test 7: remove member with its own comma ----------
t = '{\n  "a": 1,\n  "b": 2\n}'
r = json.modify(t, [{"op": "remove", "path": ["a"]}])
assert(r == '{\n  "b": 2\n}', "remove first member, got: " + r)

# ---------- Test 8: remove last member fixes the dangling comma ----------
t = '{\n  "a": 1,\n  "b": 2\n}'
r = json.modify(t, [{"op": "remove", "path": ["b"]}])
assert(r == '{\n  "a": 1\n}', "remove last member fixes comma, got: " + r)

# ---------- Test 9: own-line comments go away with the removed member ----------
t = '{\n  // about a\n  "a": 1,\n  "b": 2\n}'
r = json.modify(t, [{"op": "remove", "path": ["a"]}])
assert(r == '{\n  "b": 2\n}', "comment removed with its member, got: " + r)

# comments on untouched members survive
t = '{\n  // keep\n  "a": 1,\n  // drop\n  "b": 2\n}'
r = json.modify(t, [{"op": "remove", "path": ["b"]}])
assert(r == '{\n  // keep\n  "a": 1\n}', "untouched member comment survives, got: " + r)

# ---------- Test 10: remove array items ----------
t = '[1, 2, 3]'
r = json.modify(t, [{"op": "remove", "path": [1]}])
assert(r == '[1, 3]', "remove middle array item, got: " + r)

t = '[\n  1,\n  2\n]'
r = json.modify(t, [{"op": "remove", "path": [1]}])
assert(r == '[\n  1\n]', "remove last array item fixes comma, got: " + r)

# ---------- Test 11: multiple ops apply in order ----------
t = '{\n  "a": 1,\n  "b": 2\n}'
r = json.modify(t, [
  {"op": "set", "path": ["a"], "value": 10},
  {"op": "remove", "path": ["b"]},
  {"op": "add", "path": [], "key": "c", "value": 3}
])
assert(r == '{\n  "a": 10,\n  "c": 3\n}', "chained ops, got: " + r)
v = json.parse(r)
assert(v.a == 10, "chained ops semantics (a)")
assert(v.c == 3, "chained ops semantics (c)")

# empty op list returns the text unchanged
t = '{\n  "a": 1\n}'
r = json.modify(t, [])
assert(r == t, "empty op list is a no-op")

# ---------- Test 12: CRLF documents keep CRLF ----------
t = '{\r\n  "a": 1,\r\n  "b": 2\r\n}'
r = json.modify(t, [{"op": "remove", "path": ["b"]}])
assert(r == '{\r\n  "a": 1\r\n}', "CRLF remove, got: " + r)

t = '{\r\n  "a": 1\r\n}'
r = json.modify(t, [{"op": "add", "path": [], "key": "b", "value": 2}])
assert(r == '{\r\n  "a": 1,\r\n  "b": 2\r\n}', "CRLF add, got: " + r)

t = '{\r\n  "a": {\r\n    "x": 1\r\n  }\r\n}'
r = json.modify(t, [{"op": "set", "path": ["a"], "value": {"y": 2}}])
assert(r == '{\r\n  "a": {\r\n    "y": 2\r\n  }\r\n}', "CRLF container set, got: " + r)

# ---------- Test 13: four-space indent style is preserved ----------
t = '{\n    "a": 1,\n    "b": {\n        "c": 2\n    }\n}'
r = json.modify(t, [{"op": "set", "path": ["b", "c"], "value": 3}])
assert(r == '{\n    "a": 1,\n    "b": {\n        "c": 3\n    }\n}', "4-space scalar set, got: " + r)

r = json.modify(t, [{"op": "set", "path": ["b"], "value": {"d": 4}}])
assert(r == '{\n    "a": 1,\n    "b": {\n        "d": 4\n    }\n}', "4-space container set, got: " + r)

r = json.modify(t, [{"op": "add", "path": ["b"], "key": "e", "value": 5}])
assert(r == '{\n    "a": 1,\n    "b": {\n        "c": 2,\n        "e": 5\n    }\n}', "4-space add, got: " + r)

# ---------- Test 14: tab indent style is preserved ----------
t = '{\n\t"a": {\n\t\t"b": 1\n\t}\n}'
r = json.modify(t, [{"op": "set", "path": ["a", "b"], "value": 2}])
assert(r == '{\n\t"a": {\n\t\t"b": 2\n\t}\n}', "tab scalar set, got: " + r)

r = json.modify(t, [{"op": "add", "path": ["a"], "key": "c", "value": 3}])
assert(r == '{\n\t"a": {\n\t\t"b": 1,\n\t\t"c": 3\n\t}\n}', "tab add, got: " + r)

# ---------- Test 15: float and bool/null rendering ----------
t = '{\n  "a": 1\n}'
r = json.modify(t, [{"op": "set", "path": ["a"], "value": 0.5}])
assert(json.parse(r).a == 0.5, "float set round-trips")
r = json.modify(t, [{"op": "set", "path": ["a"], "value": true}])
assert(json.parse(r).a == true, "bool set round-trips")
r = json.modify(t, [{"op": "set", "path": ["a"], "value": void}])
assert(json.parse(r).a == void, "null set round-trips")
r = json.modify(t, [{"op": "set", "path": ["a"], "value": "he said \"hi\""}])
assert(json.parse(r).a == 'he said "hi"', "escaped string set round-trips")

# ---------- Test 16: error cases ----------
t = '{\n  "a": 1\n}'

try {
  json.modify(t, [{"op": "rename", "path": ["a"], "value": 1}])
  assert(false, "unknown op should throw")
} catch e : JsonEditError {
  # expected
} catch e {
  assert(false, "expected JsonEditError for unknown op, got: " + type(e).name)
}

try {
  json.modify(t, [{"op": "set", "path": ["a"]}])
  assert(false, "set without value should throw")
} catch e : JsonEditError {
  # expected
} catch e {
  assert(false, "expected JsonEditError for missing value, got: " + type(e).name)
}

try {
  json.modify(t, [{"op": "add", "path": [], "value": 1}])
  assert(false, "add to object without key should throw")
} catch e : JsonEditError {
  # expected
} catch e {
  assert(false, "expected JsonEditError for missing key, got: " + type(e).name)
}

try {
  json.modify(t, [{"op": "add", "path": [], "key": "a", "value": 1}])
  assert(false, "add duplicate key should throw")
} catch e : JsonEditError {
  # expected
} catch e {
  assert(false, "expected JsonEditError for duplicate key, got: " + type(e).name)
}

try {
  json.modify(t, [{"op": "add", "path": ["a"], "key": "x", "value": 1}])
  assert(false, "add into scalar should throw")
} catch e : JsonEditError {
  # expected
} catch e {
  assert(false, "expected JsonEditError for add into scalar, got: " + type(e).name)
}

try {
  json.modify(t, [{"op": "remove", "path": []}])
  assert(false, "remove root should throw")
} catch e : JsonEditError {
  # expected
} catch e {
  assert(false, "expected JsonEditError for remove root, got: " + type(e).name)
}

try {
  json.modify(t, [{"op": "set", "path": ["zzz"], "value": 1}])
  assert(false, "set missing path should throw")
} catch e : JsonEditError {
  # expected
} catch e {
  assert(false, "expected JsonEditError for missing path, got: " + type(e).name)
}

# op index and path appear in the error message
try {
  json.modify(t, [
    {"op": "set", "path": ["a"], "value": 2},
    {"op": "remove", "path": ["nope"]}
  ])
  assert(false, "second op failure should throw")
} catch e : JsonEditError {
  assert(e.message.find("op 2") >= 0, "error message carries op index, got: " + e.message)
} catch e {
  assert(false, "expected JsonEditError for second op, got: " + type(e).name)
}

# duplicate keys make the document unsafe to modify
try {
  json.modify('{"a": 1, "a": 2}', [{"op": "set", "path": ["a"], "value": 3}])
  assert(false, "duplicate keys should throw")
} catch e : JsonEditError {
  # expected
} catch e {
  assert(false, "expected JsonEditError for duplicate keys, got: " + type(e).name)
}

# malformed op entries raise TypeError
try {
  json.modify(t, [42])
  assert(false, "non-dict op should throw")
} catch e : TypeError {
  # expected
} catch e {
  assert(false, "expected TypeError for non-dict op, got: " + type(e).name)
}

try {
  json.modify(t, [{"path": []}])
  assert(false, "op without 'op' field should throw")
} catch e : TypeError {
  # expected
} catch e {
  assert(false, "expected TypeError for missing op field, got: " + type(e).name)
}

try {
  json.modify(t, "nope")
  assert(false, "non-list ops should throw")
} catch e : TypeError {
  # expected
} catch e {
  assert(false, "expected TypeError for non-list ops, got: " + type(e).name)
}

print("test_json_edit_modify: all tests passed")
