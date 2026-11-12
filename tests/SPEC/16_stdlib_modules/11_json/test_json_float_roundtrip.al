#!al
# SPEC 16.11 json: float type fidelity. Floats keep their type across a
# parse/stringify round-trip: stringify renders integral floats with an
# explicit ".0" (sign preserved), non-integral floats in shortest round-trip
# form; parse keeps any literal with a fraction or exponent float.
import json
import math

# 1) stringify: integral floats carry ".0"; sign of zero preserved.
assert(json.stringify(1.0) == "1.0", "1.0 -> " + json.stringify(1.0))
assert(json.stringify(-3.0) == "-3.0", "-3.0 -> " + json.stringify(-3.0))
assert(json.stringify(-0.0) == "-0.0", "-0.0 -> " + json.stringify(-0.0))
assert(json.stringify(0.0) == "0.0", "0.0 -> " + json.stringify(0.0))

# 2) stringify: non-integral floats use the shortest round-trip form.
assert(json.stringify(0.1) == "0.1", "0.1 -> " + json.stringify(0.1))
assert(json.stringify(2.5) == "2.5", "2.5 -> " + json.stringify(2.5))
assert(json.stringify(1e20) == "1e+20", "1e20 -> " + json.stringify(1e20))

# 3) stringify: ints stay integers without ".0"; non-finite floats -> null.
assert(json.stringify(1) == "1", "int 1 -> " + json.stringify(1))
assert(json.stringify(9007199254740993) == "9007199254740993", "beyond-2^53 int exact")
assert(json.stringify(math.nan) == "null", "NaN -> null")
assert(json.stringify(math.inf) == "null", "inf -> null")

# 4) parse: fraction/exponent literals stay float even when integral.
assert(type(json.parse("1.0")).name == "float", "1.0 float")
assert(type(json.parse("3e2")).name == "float", "3e2 float")
assert(type(json.parse("-0.0")).name == "float", "-0.0 float")
assert(type(json.parse("9007199254740993.0")).name == "float", "beyond-2^53 with .0 float")
assert(type(json.parse("42")).name == "int", "42 int")
big = json.parse("9007199254740993")
assert(type(big).name == "int" && big == 9007199254740993, "beyond-2^53 int literal exact")

# 5) round-trip: type and value survive.
for x : [1.0, -0.0, 0.1, 2.5, 1e20, 3.0] {
  rt = json.parse(json.stringify(x))
  assert(type(rt).name == "float", "rt type of " + str(x) + " is " + type(rt).name)
  assert(rt == x, "rt value of " + str(x) + " is " + str(rt))
}
rtInt = json.parse(json.stringify(42))
assert(type(rtInt).name == "int" && rtInt == 42, "int round-trip")

# 6) nested containers and float dict keys follow the same rules.
t = json.stringify({"a": 1.0, "b": [2.5]})
assert(t == "{\"a\":1.0,\"b\":[2.5]}", "nested -> " + t)
m = json.parse(t)
assert(type(m["a"]).name == "float" && m["a"] == 1.0, "nested float value")

# 7) a string that merely looks like an internal marker is never reinterpreted.
v = json.parse("{\"@@AL:F64:1.0\": \"@@AL:I64:9007199254740993\"}")
assert(v.contains("@@AL:F64:1.0"), "marker-looking key stays a string")
assert(v["@@AL:F64:1.0"] == "@@AL:I64:9007199254740993", "marker-looking value stays a string")

<: "PASS"
