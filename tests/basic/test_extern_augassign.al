# Test: extern with augmented assignment (+=)

x = 10

func f() {
  extern x
  x += 5
}

f()
assert(x == 15)

# Test: augmented with parent function scope
y = 0

func outer() {
  y = 10

  func inner() {
    extern y
    y += 20
  }

  inner()
  assert(y == 30)
}

outer()
assert(y == 0)
