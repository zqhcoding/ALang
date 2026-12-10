import json

decoded = json.parse("\"a\\u0000b\"")
assert(decoded.len == 3, "decoded NUL string length mismatch")
assert(decoded[0] == "a", "decoded NUL string prefix mismatch")
assert(decoded[1] == chr(0), "decoded NUL string byte mismatch")
assert(decoded[2] == "b", "decoded NUL string suffix mismatch")

source = "a" + chr(0) + "b"
encoded = json.stringify(source)
roundTrip = json.parse(encoded)
assert(roundTrip.len == 3, "NUL round-trip length mismatch")
assert(roundTrip[1] == chr(0), "NUL round-trip byte mismatch")
assert(roundTrip[2] == "b", "NUL round-trip suffix mismatch")

print("test_json_nul_roundtrip: PASS")
