# Test: extern keyword — basic usage
# extern x inside a function declares that x refers to the nearest enclosing scope

x = 10

func f() {
  extern x
  assert(x == 10)
  x = 20
}

f()
assert(x == 20)

# Test: extern with nested functions
y = 100

func outer() {
  extern y
  assert(y == 100)
  y = 200

  func inner() {
    extern y
    assert(y == 200)
    y = 300
  }

  inner()
  assert(y == 300)
}

outer()
assert(y == 300)
