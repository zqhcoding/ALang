function MakePair(a, b) {
  return a, b
}

a : int, b : int = MakePair(10, 20)
assert(a == 10)
assert(b == 20)

c : int, d = MakePair(30, 40)
assert(c == 30)
assert(d == 40)

e, f : int = MakePair(50, 60)
assert(e == 50)
assert(f == 60)

<: "multi-assign with type tests passed\n"
