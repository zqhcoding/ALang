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

<: "PASS: json int64 fidelity"
