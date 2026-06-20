#!al

# §11.3.12: map

function dbl(x) {
  return x * 2
}

s = {1, 2, 3}
m = s.map(dbl)
assert(m.len == 3)
assert(m.contains(2) && m.contains(4) && m.contains(6))

<: "PASS: §11.3.12 map\n"
