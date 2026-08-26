# Test json error paths - SPEC 12.3.9/12.3.10
# Updated to new SPEC semantics: parse errors throw JSONDecodeError (with
# .position/.line/.col/.doc); non-string args throw TypeError.
import json

# --- parse error paths ---

# Non-string arg throws TypeError
try {
  json.parse(42)
  assert(false)
} catch e : TypeError {
} catch e {
  assert(false, "parse(42) should throw TypeError, got: " + type(e).name)
}
try {
  json.parse(void)
  assert(false)
} catch e : TypeError {
}
try {
  json.parse([1, 2])
  assert(false)
} catch e : TypeError {
}

# No args throws TypeError
try {
  json.parse()
  assert(false)
} catch e : TypeError {
}

# Empty string throws JSONDecodeError
try {
  json.parse("")
  assert(false, "empty input should throw")
} catch e : JSONDecodeError {
  assert(e.position == 0)
  assert(e.doc == "")
} catch e {
  assert(false, "should throw JSONDecodeError, got: " + type(e).name)
}

# Malformed JSON throws JSONDecodeError with position info
try {
  json.parse("not json")
  assert(false)
} catch e : JSONDecodeError {
  assert(e.position >= 0)
  assert(e.doc == "not json")
} catch e {
  assert(false)
}
try {
  json.parse("{")
  assert(false)
} catch e : JSONDecodeError {
}

# NaN/Infinity always rejected
try {
  json.parse("NaN")
  assert(false)
} catch e : JSONDecodeError {
}
try {
  json.parse("Infinity")
  assert(false)
} catch e : JSONDecodeError {
}

# --- stringify error-free basics ---
assert(json.stringify(void) == "null")
assert(json.stringify(true) == "true")

# --- loads error paths (alias of parse) ---
try {
  json.loads(42)
  assert(false)
} catch e : TypeError {
}
try {
  json.loads("")
  assert(false)
} catch e : JSONDecodeError {
}
try {
  json.loads("not json")
  assert(false)
} catch e : JSONDecodeError {
}

print("test_json_errors: PASS")
