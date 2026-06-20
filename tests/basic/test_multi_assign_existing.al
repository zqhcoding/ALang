function MakePair(a, b) {
  return a, b
}

preexisting = 999

a, b = MakePair(10, 20)
assert(a == 10)
assert(b == 20)
assert(preexisting == 999)

// Reassign existing variable
a, b = MakePair(30, 40)
assert(a == 30)
assert(b == 40)

// Multiple vars with mix of new and existing
existingVar = "hello"
c, existingVar = MakePair(100, 200)
assert(c == 100)
assert(existingVar == 200)

<: "multi-assign existing var tests passed\n"
