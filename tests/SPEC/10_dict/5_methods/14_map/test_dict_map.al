#!al

# §10.5.14: map

function doubleVal(k, v) {
  return v * 2
}
d = {"a": 1, "b": 2, "c": 3}
r = d.map(doubleVal)
assert(r.len == 3)
assert(r["a"] == 2)
assert(r["b"] == 4)
assert(r["c"] == 6)

<: "PASS: §10.5.14 map\n"
