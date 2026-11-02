#!al
# Guard: int64-range integers survive json parse/stringify round-trips
# exactly (SPEC 12.3). cJSON parses numbers via strtod, so literals beyond
# the 2^53 double boundary used to lose low bits AND flip to float; big
# integer literals are now preserved by their raw digit text.
import json

x = json.parse('{"snowflake": 9007199254740993, "neg": -9007199254740993, "min": -9223372036854775808, "small": 42, "frac": 1.5}')
assert(x["snowflake"] == 9007199254740993, %"snowflake id must round-trip exactly, got {x["snowflake"]}")
assert(type(x["snowflake"]).name == "int", %"snowflake must be int, got {type(x["snowflake"]).name}")
assert(x["neg"] == -9007199254740993, "negative beyond 2^53 must round-trip")
assert(x["min"] == -9223372036854775808, "int64 min must round-trip")
assert(x["small"] == 42 && type(x["small"]).name == "int", "small ints unchanged")
assert(x["frac"] == 1.5 && type(x["frac"]).name == "float", "fractions unchanged")

# stringify emits the exact digits for int64 payloads
s = json.stringify(x)
assert(s.find("9007199254740993") >= 0, %"stringify must emit exact int64 digits, got {s}")

# round-trip is lossless
y = json.parse(s)
assert(y["snowflake"] == x["snowflake"], "round-trip must preserve the snowflake id")

# beyond int64 stays float (SPEC)
big = json.parse('{"v": 12345678901234567890}')
assert(type(big["v"]).name == "float", "beyond int64 must be float")

# int64 boundary tokens must degrade to float, never clamp (SPEC 12.3):
# strtoll on a magnitude beyond int64 sets ERANGE; the payload path used to
# ignore it and silently clamp 2^63 to INT64_MAX / -(2^63+1) to INT64_MIN.
b63 = json.parse("9223372036854775808")
assert(type(b63).name == "float", %"2^63 must degrade to float, got {type(b63).name}")
assert(b63 == 9223372036854775808.0, "2^63 keeps its value as float")
bneg = json.parse("-9223372036854775809")
assert(type(bneg).name == "float", %"-(2^63+1) must degrade to float, got {type(bneg).name}")
bn64 = json.parse("18446744073709551615")
assert(type(bn64).name == "float", "2^64-1 stays float")
imax = json.parse("9223372036854775807")
assert(type(imax).name == "int" && imax == 9223372036854775807, "int64 max stays int")
imin = json.parse("-9223372036854775808")
assert(type(imin).name == "int" && imin == -9223372036854775808, "int64 min stays int")
half = json.parse("4611686018427387904")
assert(type(half).name == "int" && half == 4611686018427387904, "2^62 stays int")

<: "PASS: json int64 fidelity"
