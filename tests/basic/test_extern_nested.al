# Test: extern with variable found in intermediate scope (not module)

a = 10

func level1() {
  a = 20  # level1's local a (shadows module's a)

  func level2() {
    extern a  # should resolve to level1's a (nearest enclosing)
    assert(a == 20)
    a = 30
  }

  level2()
  assert(a == 30)  # level1's a was modified
}

level1()
assert(a == 10)  # module's a unchanged

# Test: extern with variable only found in module scope
b = 100

func outer() {
  func inner() {
    extern b  # should resolve to module's b
    assert(b == 100)
    b = 200
  }

  inner()
}

outer()
assert(b == 200)
