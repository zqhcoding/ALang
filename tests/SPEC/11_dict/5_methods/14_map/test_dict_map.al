#!al

# SPEC 11.5.14: map

function DoubleVal(k, v) {
  return v * 2
}
d = {"a": 1, "b": 2, "c": 3}
r = d.map(DoubleVal)
assert(r.len == 3)
assert(r["a"] == 2)
assert(r["b"] == 4)
assert(r["c"] == 6)

<: "PASS: §11.5.14 map\n"
