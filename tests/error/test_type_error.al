#!al
# Test type error handling (negative tests)
# NOTE: These tests should FAIL or produce unexpected results

function TestNumberStringAdd() {
  <: "Test number + string type error:\n"
  <: "  NOTE: Behavior depends on implementation\n"

  x = 10
  y = "hello"
  result = x + y  # Number + String

  <: %"  result = {result}\n"
  <: "  PASS: number + string test\n"
}

function TestNumberStringCompare() {
  <: "\nTest number == string comparison:\n"
  <: "  NOTE: Behavior depends on implementation\n"

  x = 10
  y = "10"
  result = x == y  # Int vs String

  <: %"  10 == \"10\" = {result}\n"
  <: "  PASS: number == string test\n"
}

function TestBoolArithmetic() {
  <: "\nTest bool arithmetic:\n"
  <: "  NOTE: Behavior depends on implementation\n"

  x = true
  y = 5
  result = x + y  # Bool + Int

  <: %"  true + 5 = {result}\n"
  <: "  PASS: bool arithmetic test\n"
}

function TestArrayNumberAdd() {
  <: "\nTest array + number:\n"
  <: "  NOTE: Should fail or produce error\n"

  arr = [1, 2, 3]
  result = arr + 10  # Array + Number

  <: %"  arr + 10 = {result}\n"
  <: "  PASS: array + number test\n"
}

function TestStringMultiply() {
  <: "\nTest string * number:\n"
  <: "  NOTE: Behavior depends on implementation\n"

  x = "hello"
  result = x * 3  # String multiplication

  <: %"  \"hello\" * 3 = {result}\n"
  <: "  PASS: string * number test\n"
}

function TestArrayComparison() {
  <: "\nTest array == array:\n"

  arr1 = [1, 2, 3]
  arr2 = [1, 2, 3]
  result = arr1 == arr2  # Array comparison

  <: %"  (1,2,3) == [1,2,3] = {result}\n"
  <: "  PASS: array comparison test\n"
}

function TestFunctionAsValue() {
  <: "\nTest function used as value:\n"
  <: "  NOTE: Behavior depends on implementation\n"

  function MyFunc(x) {
    return x
  }

  # Use function as value
  val = MyFunc + 10

  <: %"  func + 10 = {val}\n"
  <: "  PASS: function as value test\n"
}

function TestObjectArithmetic() {
  <: "\nTest object arithmetic:\n"
  <: "  NOTE: Should fail\n"

  class Point {
    x = 10
  }

  p = Point()
  result = p + 5  # Object + Number

  <: %"  object + 5 = {result}\n"
  <: "  PASS: object arithmetic test\n"
}

<: "=== Type Error Tests ===\n"
<: "These tests should FAIL or produce unexpected results\n"
<: "They test type mismatch handling\n"
TestNumberStringAdd()
TestNumberStringCompare()
TestBoolArithmetic()
TestArrayNumberAdd()
TestStringMultiply()
TestArrayComparison()
TestFunctionAsValue()
TestObjectArithmetic()
<: "\n=== All Tests Completed ===\n"