# Test: JSON parse/stringify preserve dict key order
# Covers: json.parse inserts keys in document order and json.stringify emits
# them in the dict's insertion order, so parse -> stringify round-trips keep
# the original document key order (nested structures included).

import json

# ===== round-trip keeps document order (non-alphabetical on purpose) =====
text = '{"z": 1, "a": 2, "m": 3, "b": 4}'
d = json.parse(text)
s = json.stringify(d)
assert(s == '{"z":1,"a":2,"m":3,"b":4}', "round-trip should keep document order, got: " + s)

# ===== pretty-print keeps the same key order =====
sPretty = json.stringify(d, 2)
lines = sPretty.split("\n")
assert(lines[1].contains("\"z\""))
assert(lines[2].contains("\"a\""))
assert(lines[3].contains("\"m\""))
assert(lines[4].contains("\"b\""))

# ===== nested objects keep their own document order =====
nestedText = '{"outer": {"zz": 1, "aa": 2}, "list": [{"y": 1, "x": 2}]}'
nested = json.parse(nestedText)
assert(json.stringify(nested) == '{"outer":{"zz":1,"aa":2},"list":[{"y":1,"x":2}]}')

# ===== re-parsing the round-tripped text is order-stable =====
twice = json.parse(json.stringify(json.parse(text)))
assert(json.stringify(twice) == '{"z":1,"a":2,"m":3,"b":4}')

# ===== sortKeys=true still sorts regardless of insertion order =====
assert(json.stringify(d, 0, true) == '{"a":2,"b":4,"m":3,"z":1}')

# ===== parse into an existing-shaped config: order matches the file =====
configText = '{"defaultProvider": "ollama", "defaultModel": "qwen3:8b", "maxSteps": 15, "providers": {}}'
config = json.parse(configText)
out = json.stringify(config, 0)
assert(out.startsWith('{"defaultProvider":"ollama","defaultModel":"qwen3:8b","maxSteps":15'))

# ===== empty dict round-trip =====
assert(json.stringify(json.parse("{}")) == "{}")

print("test_json_roundtrip_order: PASS")
