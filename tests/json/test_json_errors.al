# Test json error paths - SPEC 12.3.9
import json

# --- parse error paths ---

# Non-string arg returns void
assert(json.parse(42) == void)
assert(json.parse(void) == void)
assert(json.parse(true) == void)
assert(json.parse([1, 2]) == void)

# No args returns void
assert(json.parse() == void)

# Empty string returns void
assert(json.parse("") == void)

# Malformed JSON returns void (no throw)
assert(json.parse("not json") == void)
assert(json.parse("{") == void)
assert(json.parse("[") == void)
assert(json.parse('{"x" 1}') == void)  # missing colon
assert(json.parse('{"x": 1,}') == void || type(json.parse('{"x": 1,}')).name == "dict")  # trailing comma (cJSON lenient)
assert(json.parse("[1, 2,]") == void || type(json.parse("[1, 2,]")).name == "list")  # trailing comma in array

# Trailing data after valid JSON (cJSON may parse just the first item)
r1 = json.parse('{"x": 1} extra')
# Either void or dict (impl-defined)
assert(r1 == void || type(r1).name == "dict")

# --- stringify error paths ---

# No args returns empty string
assert(json.stringify() == "")

# Single arg with various types (impl converts non-collections via SlotToCjsonItem)
r2 = json.stringify(42, true)
assert(type(r2).name == "str")
assert(r2.len > 0)

r3 = json.stringify("hello", true)
assert(type(r3).name == "str")

r4 = json.stringify(true, true)
assert(type(r4).name == "str")

r5 = json.stringify(void, true)
assert(type(r5).name == "str")

# --- dumps error paths (alias of stringify) ---

assert(json.dumps() == "")
assert(type(json.dumps(42, true)).name == "str")

# --- loads error paths (alias of parse) ---

assert(json.loads(42) == void)
assert(json.loads(void) == void)
assert(json.loads() == void)
assert(json.loads("") == void)
assert(json.loads("not json") == void)

print("test_json_errors: PASS")
