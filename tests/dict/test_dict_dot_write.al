#!al
# Guard: a dotted store on a dict instance writes through to the dict
# (issue: d.k = v landed in the object's attribute bucket while reads went
# through the dict entries, so the write was silently lost).

d = {"k": 2}
d.k = 6
assert(d["k"] == 6, "d.k = 6 must write the dict entry, got " + str(d["k"]))
d.k *= 3
assert(d["k"] == 18, "augmented dotted store writes through too, got " + str(d["k"]))
assert(d.k == 18, "dotted read sees the written value")
d["m"] = 1
assert(d.m == 1, "subscript store stays visible through the dotted read")

# Plain class instances keep their attribute-store path.
class P {
    n = 0
}
p = P()
p.n = 5
assert(p.n == 5, "class attribute store unchanged")

<: "test_dict_dot_write: PASS"
