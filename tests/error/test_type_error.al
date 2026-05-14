#!al
# Test type error handling (negative tests)
# NOTE: These tests should FAIL or produce unexpected results

function test_number_string_add() {
  <: "Test number + string type error:\n"
  <: "  NOTE: Behavior depends on implementation\n"

  x = 10
  y = "hello"
  result = x + y  # Number + String

  <: f"  result = {result}\n"
  <: "  PASS: number + string test\n"
}

function test_number_string_compare() {
  <: "\nTest number == string comparison:\n"
  <: "  NOTE: Behavior depends on implementation\n"

  x = 10
  y = "10"
  result = x == y  # Int vs String

  <: f"  10 == \"10\" = {result}\n"
  <: "  PASS: number == string test\n"
}

function test_bool_arithmetic() {
  <: "\nTest bool arithmetic:\n"
  <: "  NOTE: Behavior depends on implementation\n"

  x = true
  y = 5
  result = x + y  # Bool + Int

  <: f"  true + 5 = {result}\n"
  <: "  PASS: bool arithmetic test\n"
}

function test_array_number_add() {
  <: "\nTest array + number:\n"
  <: "  NOTE: Should fail or produce error\n"

  arr = (1, 2, 3)
  result = arr + 10  # Array + Number

  <: f"  arr + 10 = {result}\n"
  <: "  PASS: array + number test\n"
}

function test_string_multiply() {
  <: "\nTest string * number:\n"
  <: "  NOTE: Behavior depends on implementation\n"

  x = "hello"
  result = x * 3  # String multiplication

  <: f"  \"hello\" * 3 = {result}\n"
  <: "  PASS: string * number test\n"
}

function test_array_comparison() {
  <: "\nTest array == array:\n"

  arr1 = (1, 2, 3)
  arr2 = (1, 2, 3)
  result = arr1 == arr2  # Array comparison

  <: f"  (1,2,3) == (1,2,3) = {result}\n"
  <: "  PASS: array comparison test\n"
}

function test_function_as_value() {
  <: "\nTest function used as value:\n"
  <: "  NOTE: Behavior depends on implementation\n"

  function my_func(x) {
    return x
  }

  # Use function as value
  val = my_func + 10

  <: f"  func + 10 = {val}\n"
  <: "  PASS: function as value test\n"
}

function test_object_arithmetic() {
  <: "\nTest object arithmetic:\n"
  <: "  NOTE: Should fail\n"

  class Point {
    x = 10
  }

  p = Point()
  result = p + 5  # Object + Number

  <: f"  object + 5 = {result}\n"
  <: "  PASS: object arithmetic test\n"
}

<: "=== Type Error Tests ===\n"
<: "These tests should FAIL or produce unexpected results\n"
<: "They test type mismatch handling\n"
test_number_string_add()
test_number_string_compare()
test_bool_arithmetic()
test_array_number_add()
test_string_multiply()
test_array_comparison()
test_function_as_value()
test_object_arithmetic()
<: "\n=== All Tests Completed ===\n"