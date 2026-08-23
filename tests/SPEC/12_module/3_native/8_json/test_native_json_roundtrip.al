#!al
# SPEC §12.3.9 json round-trip validation
import json

# Round-trip: parse(stringify(x)) preserves data

# Simple dict
d = {"x": 1, "y": 2}
s = json.stringify(d, true)
parsed = json.parse(s)
assert(parsed["x"] == 1)
assert(parsed["y"] == 2)

# Nested dict
nested = {"a": {"b": {"c": 3}}}
sN = json.stringify(nested, true)
pN = json.parse(sN)
assert(pN["a"]["b"]["c"] == 3)

# List of ints
arr = [1, 2, 3]
sA = json.stringify(arr, true)
pA = json.parse(sA)
assert(pA.len == 3)
assert(pA[0] == 1)
assert(pA[2] == 3)

# Mixed types
mixed = [1, "two", 3.14, true, false, void]
sM = json.stringify(mixed, true)
pM = json.parse(sM)
assert(pM.len == 6)
assert(pM[0] == 1)
assert(pM[1] == "two")
assert(pM[2] == 3.14)
assert(pM[3] == true)
assert(pM[4] == false)
assert(pM[5] == void)

# Dict with nested list
dictList = {"items": [1, 2, 3], "count": 3}
sDL = json.stringify(dictList, true)
pDL = json.parse(sDL)
assert(pDL["count"] == 3)
assert(pDL["items"][0] == 1)
assert(pDL["items"][2] == 3)

# All primitive types
allTypes = {"b": true, "f": false, "n": void, "i": 42, "d": 3.14}
sAT = json.stringify(allTypes, true)
pAT = json.parse(sAT)
assert(pAT["b"] == true)
assert(pAT["f"] == false)
assert(pAT["n"] == void)
assert(pAT["i"] == 42)
assert(pAT["d"] == 3.14)

# Negative numbers
negs = {"i": -42, "f": -3.14, "arr": [-1, -2, -3]}
sNeg = json.stringify(negs, true)
pNeg = json.parse(sNeg)
assert(pNeg["i"] == -42)
assert(pNeg["f"] == -3.14)
assert(pNeg["arr"][0] == -1)

# Unicode strings
uni = {"x": "你好", "y": "世界"}
sU = json.stringify(uni, true)
pU = json.parse(sU)
assert(pU["x"] == "你好")
assert(pU["y"] == "世界")

# parse(stringify(x)) == parse(stringify(parse(stringify(x)))) (idempotent)
s_idem = json.stringify(parsed, true)
p_idem = json.parse(s_idem)
assert(p_idem["x"] == parsed["x"])
assert(p_idem["y"] == parsed["y"])
