# Test: Dict insertion-order guarantee
# Covers: dict entries keep first-insertion order; overwriting an existing key
# keeps its original position; deleting then re-inserting appends at the end;
# iteration/keys/values/items/join/toString/reduce all follow insertion order.

# ===== dict literal preserves source order =====
d = {"z": 1, "a": 2, "m": 3, "b": 4}
ks = d.keys()
assert(ks.len == 4)
assert(ks[0] == "z")
assert(ks[1] == "a")
assert(ks[2] == "m")
assert(ks[3] == "b")

vs = d.values()
assert(vs[0] == 1 && vs[1] == 2 && vs[2] == 3 && vs[3] == 4)

items = d.items()
assert(items[0][0] == "z" && items[0][1] == 1)
assert(items[3][0] == "b" && items[3][1] == 4)

# ===== for-in over iter(d) and over keys()/values() follows insertion order =====
joined = ""
for k : iter(d) {
  joined = joined + k
}
assert(joined == "zamb")

joinedKeys = ""
for k : d.keys() {
  joinedKeys = joinedKeys + k
}
assert(joinedKeys == "zamb")

valSum = 0
expect = [1, 2, 3, 4]
idx = 0
for v : d.values() {
  assert(v == expect[idx])
  valSum = valSum + v
  idx = idx + 1
}
assert(valSum == 10)

# ===== overwrite keeps the original position =====
d["a"] = 99
assert(d.keys()[1] == "a")
assert(d["a"] == 99)

d.put("z", 111)
assert(d.keys()[0] == "z")
assert(d["z"] == 111)

# ===== dict() intrinsic preserves argument order =====
d2 = dict("x", 10, "y", 20, "w", 30)
k2 = d2.keys()
assert(k2[0] == "x" && k2[1] == "y" && k2[2] == "w")

# ===== heterogeneous keys keep insertion order =====
d3 = {2.5: "f", 1: "i", "s": "str"}
k3 = d3.keys()
assert(k3[0] == 2.5 && k3[1] == 1 && k3[2] == "s")

# ===== deleting a middle entry keeps the order of the rest =====
d4 = {"a": 1, "b": 2, "c": 3, "d": 4}
d4.remove("b")
k4 = d4.keys()
assert(k4.len == 3)
assert(k4[0] == "a" && k4[1] == "c" && k4[2] == "d")

# pop also keeps the order of the remaining entries
popped = d4.pop("c")
assert(popped == 3)
k4b = d4.keys()
assert(k4b[0] == "a" && k4b[1] == "d")

# ===== re-inserting a deleted key appends at the end =====
d5 = {"a": 1, "b": 2, "c": 3}
d5.remove("a")
d5["a"] = 10
k5 = d5.keys()
assert(k5.len == 3)
assert(k5[0] == "b" && k5[1] == "c" && k5[2] == "a")

# overwrite after re-insert still keeps the (new) position
d5["a"] = 11
k5b = d5.keys()
assert(k5b[2] == "a" && d5["a"] == 11)

# ===== copy preserves insertion order and is independent =====
d6 = {"q": 1, "w": 2, "e": 3}
d6copy = d6.copy()
kc = d6copy.keys()
assert(kc[0] == "q" && kc[1] == "w" && kc[2] == "e")
d6copy["r"] = 4
assert(d6.keys().len == 3)
assert(d6copy.keys()[3] == "r")

# ===== merge: existing keys keep position, new keys append in source order =====
d7 = {"a": 1, "b": 2}
other = {"z": 26, "a": 100, "y": 25}
d7.merge(other)
k7 = d7.keys()
assert(k7.len == 4)
assert(k7[0] == "a" && k7[1] == "b" && k7[2] == "z" && k7[3] == "y")
assert(d7["a"] == 100)

# ===== slice: new dict follows the requested key order =====
d8 = {"a": 1, "b": 2, "c": 3, "d": 4}
d8s = d8.slice(["c", "a"])
k8 = d8s.keys()
assert(k8[0] == "c" && k8[1] == "a")

# ===== map/filter preserve order in the resulting dict =====
function DoubleVal(k, v) {
  return v * 2
}
d9 = {"b": 2, "a": 1, "c": 3}
d9m = d9.map(DoubleVal)
k9 = d9m.keys()
assert(k9[0] == "b" && k9[1] == "a" && k9[2] == "c")

function IsEven(k, v) {
  return v % 2 == 0
}
d9f = d9.filter(IsEven)
k9f = d9f.keys()
assert(k9f.len == 1)
assert(k9f[0] == "b")

# ===== reduce without initial starts from the first inserted value =====
function FirstKey(acc, k, v) {
  return acc
}
d10 = {"m": 1, "n": 2, "o": 3}
assert(d10.reduce(FirstKey) == 1)

# ===== join and toString follow insertion order =====
assert(d10.join("-") == "m-n-o")
s10 = d10.toString()
assert(s10 == "{m: 1, n: 2, o: 3}")

# ===== clear empties everything; later inserts define a fresh order =====
d10.clear()
assert(d10.empty())
d10["second"] = 2
d10["first"] = 1
k10 = d10.keys()
assert(k10[0] == "second" && k10[1] == "first")

# ===== mass insert + mass erase (tombstone compaction) keeps order =====
big = {}
for i : range(0, 500) {
  big.put(%"k{i}", i)
}
assert(big.len == 500)
assert(big.keys()[0] == "k0")
assert(big.keys()[499] == "k499")

for i : range(0, 500) {
  if i % 2 == 0 {
    big.remove(%"k{i}")
  }
}
assert(big.len == 250)
oddKeys = big.keys()
for i : range(0, 250) {
  assert(oddKeys[i] == %"k{2 * i + 1}")
}

# interleave erase and insert: new keys always append at the end
big.remove("k1")
big["k501"] = 501
lastKeys = big.keys()
assert(lastKeys[0] == "k3")
assert(lastKeys[lastKeys.len - 1] == "k501")
assert(!big.contains("k1"))

# erase everything, then rebuild a fresh order
for i : range(0, 500) {
  if i % 2 == 1 {
    big.remove(%"k{i}")
  }
}
big.remove("k501")
assert(big.empty())
big["b"] = 1
big["a"] = 2
assert(big.keys()[0] == "b" && big.keys()[1] == "a")

print("test_dict_insertion_order: PASS")
