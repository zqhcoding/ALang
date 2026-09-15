# Tests for json.locate and json.edit primitives.
import json

# ---------- locate: scalars, nesting, array indices, root ----------
t = '{\n  "a": {\n    "b": [10, 20]\n  },\n  "c": "x"\n}'

r = json.locate(t, ["a"])
assert(r.kind == "object", "locate object kind")
assert(r.open == t.find("{\n    \"b\""), "open brace position")
assert(r.close == t.find("}"), "close brace position")  # first '}' closes the inner object

r = json.locate(t, ["a", "b", 1])
assert(r.kind == "value", "locate array element")
assert(t[r.start:r.end] == "20", "element text slice, got: " + t[r.start:r.end])

r = json.locate(t, ["c"])
assert(r.kind == "value", "locate string value")
assert(t[r.start:r.end] == "\"x\"", "string token includes quotes")

r = json.locate(t, [])
assert(r.kind == "object", "empty path -> root")

# triviaStart: leading own-line comments belong to the member
t2 = '{\n  // about a\n  "a": 1\n}'
r = json.locate(t2, ["a"])
assert(r.triviaStart == 1, "trivia includes own-line comment")

# ---------- locate: error cases ----------
try {
  json.locate(t, ["missing"])
  assert(false, "missing key should throw")
} catch e : JsonEditError {
  # expected
} catch e {
  assert(false, "expected JsonEditError, got: " + type(e).name)
}

try {
  json.locate(t, ["a", 0])
  assert(false, "int index into object should throw")
} catch e : JsonEditError {
  # expected
} catch e {
  assert(false, "expected JsonEditError, got: " + type(e).name)
}

try {
  json.locate(t, ["a", "b", 5])
  assert(false, "out-of-range index should throw")
} catch e : JsonEditError {
  # expected
} catch e {
  assert(false, "expected JsonEditError, got: " + type(e).name)
}

try {
  json.locate(t, ["c", "d"])
  assert(false, "descending into scalar should throw")
} catch e : JsonEditError {
  # expected
} catch e {
  assert(false, "expected JsonEditError, got: " + type(e).name)
}

try {
  json.locate('{"a": oops}', ["a"])
  assert(false, "scan failure should surface as JsonEditError")
} catch e : JsonEditError {
  # expected
} catch e {
  assert(false, "expected JsonEditError, got: " + type(e).name)
}

# ---------- edit: single replacement ----------
t = '{"model": "gpt4", "n": 1}'
gStart = t.find("\"gpt4\"")
r = json.edit(t, [{"start": gStart, "end": gStart + 6, "text": "\"claude\""}])
assert(r == '{"model": "claude", "n": 1}', "single edit, got: " + r)
assert(json.parse(r).model == "claude", "edited text re-parses")

# ---------- edit: multiple non-overlapping replacements ----------
t = '{"a": 1, "b": 2, "c": 3}'
r = json.edit(t, [
  {"start": t.find("1"), "end": t.find("1") + 1, "text": "10"},
  {"start": t.find("2"), "end": t.find("2") + 1, "text": "20"},
  {"start": t.find("3"), "end": t.find("3") + 1, "text": "30"}
])
assert(r == '{"a": 10, "b": 20, "c": 30}', "multiple edits, got: " + r)

# edits are applied by offset, input order does not matter
r = json.edit(t, [
  {"start": t.find("3"), "end": t.find("3") + 1, "text": "30"},
  {"start": t.find("1"), "end": t.find("1") + 1, "text": "10"}
])
assert(r == '{"a": 10, "b": 2, "c": 30}', "order-independent application, got: " + r)

# ---------- edit: insertion (start == end) and deletion ----------
t = '{"a": 1}'
r = json.edit(t, [{"start": 7, "end": 7, "text": ", \"b\": 2"}])
assert(r == '{"a": 1, "b": 2}', "insertion edit, got: " + r)

t = '{"a": 1, "b": 2}'
r = json.edit(t, [{"start": t.find(", \"b\""), "end": t.find("2") + 1, "text": ""}])
assert(r == '{"a": 1}', "deletion edit, got: " + r)

# ---------- edit: preserves everything outside the range ----------
t = '{\n  // keep me\n  "a": 1, // and me\n  "b": 2\n}'
r = json.edit(t, [{"start": t.find("1"), "end": t.find("1") + 1, "text": "42"}])
assert(r.find("// keep me") > 0, "comment preserved")
assert(r.find("// and me") > 0, "trailing comment preserved")
assert(json.parse(r).a == 42, "semantic result")

# ---------- edit: error cases ----------
t = '{"a": 1, "b": 2}'

# overlapping ranges
try {
  json.edit(t, [
    {"start": 0, "end": 5, "text": "x"},
    {"start": 3, "end": 7, "text": "y"}
  ])
  assert(false, "overlap should throw")
} catch e : JsonEditError {
  # expected
} catch e {
  assert(false, "expected JsonEditError, got: " + type(e).name)
}

# out of bounds
try {
  json.edit(t, [{"start": 0, "end": 100, "text": "x"}])
  assert(false, "out of bounds should throw")
} catch e : JsonEditError {
  # expected
} catch e {
  assert(false, "expected JsonEditError, got: " + type(e).name)
}

# start > end
try {
  json.edit(t, [{"start": 5, "end": 3, "text": "x"}])
  assert(false, "start > end should throw")
} catch e : JsonEditError {
  # expected
} catch e {
  assert(false, "expected JsonEditError, got: " + type(e).name)
}

# missing fields
try {
  json.edit(t, [{"start": 0, "end": 1}])
  assert(false, "missing text field should throw")
} catch e : TypeError {
  # expected
} catch e {
  assert(false, "expected TypeError, got: " + type(e).name)
}

# non-list edits argument
try {
  json.edit(t, "nope")
  assert(false, "non-list edits should throw")
} catch e : TypeError {
  # expected
} catch e {
  assert(false, "expected TypeError, got: " + type(e).name)
}

# Unicode: offsets are codepoint indices
t = '{"emoji": "aπb"}'
piStart = t.find("aπb")
r = json.edit(t, [{"start": piStart + 1, "end": piStart + 2, "text": "o"}])
assert(r == '{"emoji": "aob"}', "codepoint-based edit, got: " + r)

print("test_json_edit_locate_edit: all tests passed")
