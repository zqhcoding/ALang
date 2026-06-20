#!al

# §11.3.13: filter

function odd(x) {
  return x % 2 == 1
}

s = {1, 2, 3, 4}
f = s.filter(odd)
assert(f.len == 2)
assert(f.contains(1) && f.contains(3))

<: "PASS: §11.3.13 filter\n"
