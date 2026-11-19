#!al

# map

function Dbl(x) {
  return x * 2
}

s = {1, 2, 3}
m = s.map(Dbl)
assert(m.len == 3)
assert(m.contains(2) && m.contains(4) && m.contains(6))

<: "PASS: map\n"
