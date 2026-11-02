#!al

# SPEC 12.3.13: filter

function Odd(x) {
  return x % 2 == 1
}

s = {1, 2, 3, 4}
f = s.filter(Odd)
assert(f.len == 2)
assert(f.contains(1) && f.contains(3))

<: "PASS: §12.3.13 filter\n"
