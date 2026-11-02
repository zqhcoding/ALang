#!al

# SPEC 11.5.16: reduce

function SumAll(acc, k, v) {
  return acc + v
}
d = {"a": 1, "b": 2, "c": 3}
assert(d.reduce(SumAll, 0) == 6)
assert(d.reduce(SumAll, 10) == 16)

<: "PASS: §11.5.16 reduce\n"
