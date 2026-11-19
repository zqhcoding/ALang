// multiple return values

function MakePair(a, b) {
  return a, b
}

function MakeTriple(a, b, c) {
  return a, b, c
}

// multiple return values return a list
result = MakePair(10, 20)
assert(result.len == 2)
assert(result[0] == 10)
assert(result[1] == 20)

// three return values
result = MakeTriple(1, 2, 3)
assert(result.len == 3)
assert(result[0] == 1)
assert(result[1] == 2)
assert(result[2] == 3)

// combined with multiple-assignment destructuring
x, y = MakePair(30, 40)
assert(x == 30)
assert(y == 40)

// a single return value is unaffected
function SingleReturn(x) {
  return x
}
v = SingleReturn(42)
assert(v == 42)

<: "PASS: multi-return\n"
