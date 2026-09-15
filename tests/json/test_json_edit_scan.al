# Tests for json.scan: JSONC-aware structural scan with text spans.
import json

# ---------- Test 1: object with own-line comment, trailing comment, // inside string ----------
t = '{\n  // header\n  "a": 1, // tail\n  "b": "x//y"\n}'
s = json.scan(t)
assert(s.kind == "object", "root kind")
assert(s.open == 0, "open brace at 0")
assert(s.close == len(t) - 1, "close brace at end")
assert(len(s.entries) == 2, "two entries")

aKey = t.find("\"a\"")
assert(s.entries[0].key == "a", "first key")
assert(s.entries[0].keyStart == aKey, "keyStart points at opening quote")
# '"a": ' is 5 chars between key start and value start
assert(s.entries[0].val.start == aKey + 5, "value start after colon")
assert(s.entries[0].val.end == aKey + 6, "value end after '1'")
assert(s.entries[0].comma == t.find("1,") + 1, "comma right after value")
# member trivia starts right after the open brace (before own-line comment)
assert(s.entries[0].triviaStart == 1, "own-line comment belongs to member trivia")

bKey = t.find("\"b\"")
assert(s.entries[1].keyStart == bKey, "second keyStart")
# '// tail' is a trailing comment of "a": excluded from b's trivia
tailStart = t.find("// tail")
assert(s.entries[1].triviaStart == tailStart + 7, "trailing comment excluded, newline kept")
# the string value "x//y" must be scanned as one value despite '//'
assert(s.entries[1].val.kind == "value", "string value kind")
assert(s.entries[1].val.start == bKey + 5, "string value start")
assert(s.entries[1].val.end == bKey + 11, "string value end (contains //)")

# ---------- Test 2: block comments ----------
t = '{ /* c */ "a": 1 }'
s = json.scan(t)
assert(s.entries[0].keyStart == t.find("\"a\""), "key after block comment")
# /* c */ shares a line with '{' -> trailing trivia of '{', not member trivia
assert(s.entries[0].triviaStart == t.find("/* c */") + 7, "same-line block comment excluded")

t = '{\n  /* own */\n  "a": 1\n}'
s = json.scan(t)
assert(s.entries[0].triviaStart == 1, "own-line block comment belongs to member")

# ---------- Test 3: trailing comma is tolerated and recorded ----------
t = '{"a": 1, "b": 2,}'
s = json.scan(t)
assert(len(s.entries) == 2, "trailing comma adds no entry")
assert(s.entries[1].comma == t.find(",}"), "trailing comma recorded on last entry")
assert(s.entries[0].comma == t.find("1,") + 1, "regular comma recorded")

# ---------- Test 4: duplicate keys mark the tree unsafe ----------
t = '{"a": 1, "a": 2}'
s = json.scan(t)
assert(s.unsafe == true, "duplicate keys -> unsafe")
assert(len(s.entries) == 2, "both duplicate entries present")

# without duplicates the flag is absent (accessing it raises AttributeError)
t = '{"a": 1, "b": 2}'
s = json.scan(t)
threw = false
try {
  assert(s.unsafe == true, "placeholder")
} catch e {
  threw = true
}
assert(threw, "unsafe flag absent when no duplicate keys")

# ---------- Test 5: arrays and nesting ----------
t = '[\n  1,\n  [2, 3]\n]'
s = json.scan(t)
assert(s.kind == "array", "root array")
assert(len(s.items) == 2, "two items")
assert(s.items[0].val.kind == "value", "scalar item")
assert(s.items[0].comma == t.find("1,") + 1, "item comma")
assert(s.items[1].val.kind == "array", "nested array")
inner = s.items[1].val
assert(len(inner.items) == 2, "nested items")
assert(inner.open == t.find("[2"), "nested open")
assert(inner.close == t.find("3]") + 1, "nested close")

# ---------- Test 6: indentUnit detection ----------
assert(json.scan('{"a": 1}').indentUnit == "", "single-line file is compact")
assert(json.scan('{\n  "a": 1\n}').indentUnit == "  ", "two-space unit")
assert(json.scan('{\n    "a": 1,\n    "b": 2\n}').indentUnit == "    ", "four-space unit")
assert(json.scan('{\n\t"a": 1\n}').indentUnit == "\t", "tab unit")

# ---------- Test 7: escaped keys are decoded ----------
t = '{"a\\nb": 1}'
s = json.scan(t)
assert(s.entries[0].key == "a\nb", "escaped key decoded")
assert(s.entries[0].keyStart == 1, "keyStart at raw token")

# ---------- Test 8: top-level scalars ----------
s = json.scan("42")
assert(s.kind == "value", "scalar root kind")
assert(s.start == 0, "scalar start")
assert(s.end == 2, "scalar end")
s = json.scan('"hi"')
assert(s.kind == "value", "string root")
s = json.scan("true")
assert(s.kind == "value", "bool root")
s = json.scan("null")
assert(s.kind == "value", "null root")

# ---------- Test 9: leading comment before root ----------
t = '// doc comment\n{"a": 1}'
s = json.scan(t)
assert(s.kind == "object", "root after comment")
assert(s.triviaStart == 0, "root trivia includes leading comment")

# ---------- Test 10: CRLF line endings ----------
t = '{\r\n  "a": 1,\r\n  "b": 2\r\n}'
s = json.scan(t)
assert(s.kind == "object", "CRLF scan")
assert(s.indentUnit == "  ", "CRLF indent detection")
assert(s.entries[1].keyStart == t.find("\"b\""), "CRLF offsets")

# ---------- Test 11: error cases ----------
try {
  json.scan('{"a": 1')
  assert(false, "unterminated object should throw")
} catch e : JsonEditError {
  # expected
} catch e {
  assert(false, "expected JsonEditError, got: " + type(e).name)
}

try {
  json.scan('{a: 1}')
  assert(false, "bare key should throw")
} catch e : JsonEditError {
  # expected
} catch e {
  assert(false, "expected JsonEditError, got: " + type(e).name)
}

try {
  json.scan('{"a": }')
  assert(false, "missing value should throw")
} catch e : JsonEditError {
  # expected
} catch e {
  assert(false, "expected JsonEditError, got: " + type(e).name)
}

try {
  json.scan('{"a": 1} extra')
  assert(false, "trailing content should throw")
} catch e : JsonEditError {
  # expected
} catch e {
  assert(false, "expected JsonEditError, got: " + type(e).name)
}

try {
  json.scan('{"a": 1, /* never closed')
  assert(false, "unterminated comment should throw")
} catch e : JsonEditError {
  # expected
} catch e {
  assert(false, "expected JsonEditError, got: " + type(e).name)
}

# depth limit (64)
deep = ""
i = 0
while i < 70 {
  deep += "["
  i += 1
}
deep += "1"
i = 0
while i < 70 {
  deep += "]"
  i += 1
}
try {
  json.scan(deep)
  assert(false, "depth limit should throw")
} catch e : JsonEditError {
  # expected
} catch e {
  assert(false, "expected JsonEditError, got: " + type(e).name)
}

# shallow nesting still works
ok = "[[1]]"
s = json.scan(ok)
assert(s.items[0].val.items[0].val.start == 2, "nested scalar position")

# ---------- Test 12: scan does not accept non-string ----------
try {
  json.scan(42)
  assert(false, "non-string should throw")
} catch e : TypeError {
  # expected
} catch e {
  assert(false, "expected TypeError, got: " + type(e).name)
}

print("test_json_edit_scan: all tests passed")
