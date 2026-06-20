#!al

# §10.5.16: reduce

function sumAll(acc, k, v) {
  return acc + v
}
d = {"a": 1, "b": 2, "c": 3}
assert(d.reduce(sumAll, 0) == 6)
assert(d.reduce(sumAll, 10) == 16)

<: "PASS: §10.5.16 reduce\n"
