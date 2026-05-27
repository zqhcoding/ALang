#!al
# Test boundary conditions for class attributes

class BoundaryClass {
  # No attributes - empty class
}

class MinimalClass {
  x = 0
}

function test_boundary_class() {
  <: "Test boundary class conditions:\n"

  # Empty class instantiation
  e = BoundaryClass()
  <: %"  Empty class created\n"

  # Minimal class instantiation
  m = MinimalClass()
  <: %"  Minimal class x = {m.x}\n"

  <: "  PASS: boundary class conditions\n"
}

test_boundary_class()