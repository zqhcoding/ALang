function MakePair(a, b) {
  return a, b
}

function MakeTriple(a, b, c) {
  return a, b, c
}

a, b = MakePair(10, 20)
assert(a == 10)
assert(b == 20)

x, y, z = MakeTriple(1, 2, 3)
assert(x == 1)
assert(y == 2)
assert(z == 3)

// Single target still works
r = MakePair(30, 40)
assert(r[0] == 30)
assert(r[1] == 40)

<: "multi-assign tests passed\n"
