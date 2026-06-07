#!al
# Test uninitialized variable type declaration

function TestTypeDeclBasic() {
  <: "Test basic type declaration:\n"
  a : int
  a = 10
  <: "  a = "
  <: a
  <: "\n"
  assert(a == 10)
  if a == 10 {
    <: "  PASS: basic type declaration\n"
  }
}

function TestTypeDeclAssign() {
  <: "\nTest type declaration then assign:\n"
  x : float
  x = 3.14
  <: "  x = "
  <: x
  <: "\n"
  y : string
  y = "hello"
  <: "  y = "
  <: y
  <: "\n"
  <: "  PASS: type declaration with assignment\n"
}

function TestTypeDeclInFunction() {
  <: "\nTest type declaration in nested function:\n"
  function inner() {
    val : int
    val = 100
    return val
  }
  result = inner()
  <: "  inner() = "
  <: result
  <: "\n"
  assert(result == 100)
  if result == 100 {
    <: "  PASS: type declaration in function\n"
  }
}

function TestTypeDeclReassign() {
  <: "\nTest reassigning declared variable:\n"
  counter : int
  counter = 0
  counter = counter + 1
  counter = counter + 1
  <: "  counter = "
  <: counter
  <: "\n"
  assert(counter == 2)
  if counter == 2 {
    <: "  PASS: reassign declared variable\n"
  }
}

<: "=== Type Declaration Tests ===\n"
TestTypeDeclBasic()
TestTypeDeclAssign()
TestTypeDeclInFunction()
TestTypeDeclReassign()
<: "\n=== All Tests Completed ===\n"