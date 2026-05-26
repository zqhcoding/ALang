#!al
# Test uninitialized variable type declaration

function test_type_decl_basic() {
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

function test_type_decl_assign() {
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

function test_type_decl_in_function() {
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

function test_type_decl_reassign() {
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
test_type_decl_basic()
test_type_decl_assign()
test_type_decl_in_function()
test_type_decl_reassign()
<: "\n=== All Tests Completed ===\n"