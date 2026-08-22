# Test json round-trip: parse(stringify(x)) - SPEC 12.3.9
import json

# Round-trip: simple dict
d = {"x": 1, "y": 2}
s = json.stringify(d, true)
parsed = json.parse(s)
assert(parsed["x"] == 1)
assert(parsed["y"] == 2)

# Round-trip: nested dict
nested = {"a": {"b": {"c": 3}}}
sN = json.stringify(nested, true)
pN = json.parse(sN)
assert(pN["a"]["b"]["c"] == 3)

# Round-trip: list of ints
arr = [1, 2, 3, 4, 5]
sA = json.stringify(arr, true)
pA = json.parse(sA)
assert(pA.len == 5)
assert(pA[0] == 1)
assert(pA[4] == 5)

# Round-trip: list of mixed types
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

# Round-trip: dict with nested list
dictList = {"items": [1, 2, 3], "count": 3}
sDL = json.stringify(dictList, true)
pDL = json.parse(sDL)
assert(pDL["count"] == 3)
assert(pDL["items"][0] == 1)
assert(pDL["items"][2] == 3)

# Round-trip: dict with bool/null/int/float
allTypes = {"b": true, "f": false, "n": void, "i": 42, "d": 3.14}
sAT = json.stringify(allTypes, true)
pAT = json.parse(sAT)
assert(pAT["b"] == true)
assert(pAT["f"] == false)
assert(pAT["n"] == void)
assert(pAT["i"] == 42)
assert(pAT["d"] == 3.14)

# Round-trip: negative numbers
negs = {"i": -42, "f": -3.14, "arr": [-1, -2, -3]}
sNeg = json.stringify(negs, true)
pNeg = json.parse(sNeg)
assert(pNeg["i"] == -42)
assert(pNeg["f"] == -3.14)
assert(pNeg["arr"][0] == -1)
assert(pNeg["arr"][2] == -3)

# Round-trip: empty containers
e1 = {}
sE1 = json.stringify(e1, true)
pE1 = json.parse(sE1)
assert(type(pE1).name == "dict")
assert(pE1.len == 0)

e2 = []
sE2 = json.stringify(e2, true)
pE2 = json.parse(sE2)
assert(type(pE2).name == "list")
assert(pE2.len == 0)

# Round-trip: string with special chars
strs = {"x": "hello world", "y": "tab\there"}
sS = json.stringify(strs, true)
pS = json.parse(sS)
assert(pS["x"] == "hello world")
assert(pS["y"] == "tab\there")

# Round-trip: Unicode strings
uni = {"x": "你好", "y": "世界"}
sU = json.stringify(uni, true)
pU = json.parse(sU)
assert(pU["x"] == "你好")
assert(pU["y"] == "世界")

print("test_json_roundtrip: PASS")
