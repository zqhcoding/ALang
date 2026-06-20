#!al
import json
assert(type(json).name == "object")
s = json.stringify({"a": 1})
assert(s != void)
d = json.parse(s)
assert(d["a"] == 1)
