#!al
# json.dumps/loads are documented aliases of stringify/parse (SPEC 16.11);
# the canonical-form table keeps both legal (spec 24.7).
import json

obj = {"name": "al", "nums": [1, 2, 3]}

s1 = json.stringify(obj)
s2 = json.dumps(obj)
assert(s1 == s2, "dumps must equal stringify")

r1 = json.parse(s1)
r2 = json.loads(s1)
assert(r1["name"] == "al" && r2["name"] == "al", "loads must equal parse")
assert(json.loads(json.dumps([1, "x", true]))[2] == true, "alias roundtrip")
<: "PASS: json dumps/loads aliases"
