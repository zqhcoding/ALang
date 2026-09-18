#!al
# Dict method battery (SPEC 10.5). Container == is object identity, so value
# checks go through keys/values/len/contains rather than dict == dict.
# Insertion-order rules are pinned by test_dict_insertion_order.al.

# get: missing -> void, or the default
d = {"a": 1}
assert(d.get("a") == 1)
assert(d.get("zz") == void)
assert(d.get("zz", 5) == 5)

# contains / has
assert(d.contains("a") == true && d.has("zz") == false)

# pop: with default / without
assert(d.pop("a") == 1 && d.len == 0)
assert(d.pop("zz", 7) == 7)
ok = false
try {
    d.pop("zz")
} catch e {
    ok = true
}
assert(ok, "pop of missing key without default must raise")

# put / insert return self, chainable
e = {}
assert(e.put("x", 1).put("y", 2).insert("z", 3).len == 3)

# remove returns self; missing key keeps dict intact
assert(e.remove("zz").len == 3)

# merge: in-place on the target, returns self, source values overwrite
f = {"x": 100}
assert(f.merge(e).len == 3)
assert(f["x"] == 1, "source value overwrites the target's entry")
assert(f["y"] == 2 && f["z"] == 3)

# copy is shallow-independent
g = {"k": [1, 2]}
h = g.copy()
h["k"] = 9
assert(g["k"][0] == 1 && g["k"][1] == 2)

# keys / values / items insertion order
ord = {"b": 2, "a": 1, "c": 3}
ks = ord.keys()
assert(ks[0] == "b" && ks[1] == "a" && ks[2] == "c")
vs = ord.values()
assert(vs[0] == 2 && vs[1] == 1 && vs[2] == 3)
items = ord.items()
assert(items[1][0] == "a" && items[1][1] == 1)

# slice(keys) -> new dict with selected keys, insertion order preserved
sub = ord.slice(["c", "b"])
sk = sub.keys()
assert(sk[0] == "c" && sk[1] == "b" && sub.len == 2)

# map(func(key, value)) -> new dict
function Double(k, v) {
    return v * 2
}
mp = ord.map(Double)
assert(mp.len == 3 && mp["b"] == 4 && mp["a"] == 2 && mp["c"] == 6)

# filter(func(key, value)) keeps entries where predicate is true
function KeepBig(k, v) {
    return v >= 2
}
fp = ord.filter(KeepBig)
assert(fp.len == 2 && fp.contains("b") && fp.contains("c"))

# reduce(func(acc, key, value))
function Collect(acc, k, v) {
    return acc + v
}
assert(ord.reduce(Collect, 0) == 6)

# join: keys only, insertion order
assert(ord.join(",") == "b,a,c")

# heterogeneous keys stay independent (SPEC 10.1)
hk = {}
hk[1] = "int"
hk["1"] = "str"
hk[true] = "bool"
assert(hk.len == 3)
assert(hk[1] == "int" && hk["1"] == "str" && hk[true] == "bool")

# updating a key does not move its position
upd = {"a": 1, "b": 2}
upd["a"] = 10
ku = upd.keys()
assert(ku[0] == "a" && ku[1] == "b")

# clear
cl = {"a": 1}
cl.clear()
assert(cl.len == 0 && cl.empty())

<: "dict-methods-battery OK"
