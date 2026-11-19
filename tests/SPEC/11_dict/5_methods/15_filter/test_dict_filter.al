#!al

# filter

function IsEven(k, v) {
  return v % 2 == 0
}
d = {"a": 1, "b": 2, "c": 3, "d": 4}
r = d.filter(IsEven)
assert(r.len == 2)
assert(r["b"] == 2)
assert(r["d"] == 4)

<: "PASS: filter\n"
