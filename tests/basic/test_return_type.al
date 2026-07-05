#!al
# Test function return type annotation

function Add(a, b) : int {
  return a + b
}

function Multiply(x, y) : float {
  return x * y
}

function Greet(name) : string {
  return "Hello, " + name
}

function IsPositive(n) : bool {
  return n > 0
}

function NoReturn() : void {
  <: "This function returns void"
}

<: "=== Return Type Annotation Tests ===\n"

result1 = Add(10, 20)
<: "Add(10, 20) = "
<: result1
<: "\n"
assert(result1 == 30)

result2 = Multiply(3.0, 4.0)
<: "Multiply(3.0, 4.0) = "
<: result2
<: "\n"
assert(result2 == 12.0)

result3 = Greet("World")
<: "Greet('World') = "
<: result3
<: "\n"
assert(result3 == "Hello, World")

result4 = IsPositive(5)
<: "is_positive(5) = "
<: result4
<: "\n"
assert(result4)

NoReturn()

<: "\n=== All Tests Passed ===\n"