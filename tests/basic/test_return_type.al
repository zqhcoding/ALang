#!al
# Test function return type annotation

function add(a, b) : int {
  return a + b
}

function multiply(x, y) : float {
  return x * y
}

function greet(name) : string {
  return "Hello, " + name
}

function is_positive(n) : bool {
  return n > 0
}

function no_return() : void {
  <: "This function returns void"
}

<: "=== Return Type Annotation Tests ===\n"

<: "add(10, 20) = "
<: add(10, 20)
<: "\n"

<: "multiply(3.0, 4.0) = "
<: multiply(3.0, 4.0)
<: "\n"

<: "greet('World') = "
<: greet("World")
<: "\n"

<: "is_positive(5) = "
<: is_positive(5)
<: "\n"

no_return()

<: "\n=== All Tests Passed ===\n"