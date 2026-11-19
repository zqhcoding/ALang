// multiple assignment (destructuring)

// destructure from a function return value
function MakePair(a, b) {
  return a, b
}
a, b = MakePair(10, 20)
assert(a == 10)
assert(b == 20)

// destructure from an existing list
c = [1, 2, 3, 4, 5]
x, y = c
assert(x == 1)
assert(y == 2)

// fewer left-side variables than list elements
m, n = [10, 20, 30, 40]
assert(m == 10)
assert(n == 20)

// with type annotations
p : int, q : int = MakePair(5, 6)
assert(p == 5)
assert(q == 6)

// with type annotations + literal RHS: element types inferred at compile time, constrained by the annotation
r : int, s : int = [7, 8]
assert(r == 7)
assert(s == 8)

<: "PASS: multi-assign\n"
