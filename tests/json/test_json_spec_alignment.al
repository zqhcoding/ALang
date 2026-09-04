# SPEC 12.3.10 alignment guards: typed errors, cycle detection, codepoint positions
import json

# --- stringify: indent must be int or void ---
try {
  json.stringify({"a": 1}, "2")
  assert(false, "string indent should throw TypeError")
} catch e : TypeError {
} catch e {
  assert(false, "expected TypeError, got: " + type(e).name)
}

try {
  json.stringify({"a": 1}, true)
  assert(false, "bool indent should throw TypeError")
} catch e : TypeError {
} catch e {
  assert(false, "expected TypeError, got: " + type(e).name)
}

# --- stringify: sortKeys must be bool ---
try {
  json.stringify({"a": 1}, 2, 1)
  assert(false, "int sortKeys should throw TypeError")
} catch e : TypeError {
} catch e {
  assert(false, "expected TypeError, got: " + type(e).name)
}

# --- stringify: value argument required ---
try {
  json.stringify()
  assert(false, "stringify with no args should throw TypeError")
} catch e : TypeError {
} catch e {
  assert(false, "expected TypeError, got: " + type(e).name)
}

# --- stringify: void value maps to null (SPEC table) ---
assert(json.stringify(void) == "null")
assert(json.dumps({"k": void}) == "{\"k\":null}")

# --- stringify: circular reference -> ValueError ---
a = [1, 2]
b = {"x": a}
a.append(b)
try {
  json.stringify(a)
  assert(false, "circular reference should throw ValueError")
} catch e : ValueError {
} catch e {
  assert(false, "expected ValueError, got: " + type(e).name)
}

d1 = {"p": 1}
d2 = {"q": d1}
d1["self"] = d2
try {
  json.stringify(d1)
  assert(false, "circular dict should throw ValueError")
} catch e : ValueError {
} catch e {
  assert(false, "expected ValueError, got: " + type(e).name)
}

# Self-referencing list
c = [1]
c.append(c)
try {
  json.stringify(c)
  assert(false, "self-referencing list should throw ValueError")
} catch e : ValueError {
} catch e {
  assert(false, "expected ValueError, got: " + type(e).name)
}

# --- parse: jsonc must be bool ---
try {
  json.parse("[1, 2]", 1)
  assert(false, "int jsonc should throw TypeError")
} catch e : TypeError {
} catch e {
  assert(false, "expected TypeError, got: " + type(e).name)
}

try {
  json.parse("[1, 2]", "yes")
  assert(false, "str jsonc should throw TypeError")
} catch e : TypeError {
} catch e {
  assert(false, "expected TypeError, got: " + type(e).name)
}

# --- parse: non-string text -> TypeError ---
try {
  json.parse(42)
  assert(false, "non-string text should throw TypeError")
} catch e : TypeError {
} catch e {
  assert(false, "expected TypeError, got: " + type(e).name)
}

# --- parse: .position is a codepoint index (B8) ---
# Invalid JSON after a multi-byte character: "{\"\u4e2d\u6587\": 1,,}"
doc = "{\"中文\": 1,,}"
try {
  json.parse(doc, jsonc=false)
  assert(false, "trailing comma in strict mode should throw")
} catch e : JSONDecodeError {
  assert(e.position >= 0, "position should be a codepoint index")
  assert(e.line >= 1)
  assert(e.col >= 1)
  assert(e.doc == doc)
} catch e {
  assert(false, "expected JSONDecodeError, got: " + type(e).name)
}

print("test_json_spec_alignment: PASS")
