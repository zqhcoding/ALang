#!al
# Test runtime error handling (negative tests)
# NOTE: These tests should FAIL or crash at runtime

function TestDivisionByZero() {
  <: "Test division by zero:\n"
  <: "  NOTE: This should fail\n"

  x = 10
  y = 0
  result = x / y

  <: %"  result = {result}\n"
  assert(false, 'division by zero should error')
}

function TestArrayOutOfBounds() {
  <: "\nTest array out of bounds:\n"
  <: "  NOTE: This should fail\n"

  arr = [1, 2, 3]
  val = arr[100]  # Index beyond length

  <: %"  arr[100] = {val}\n"
  assert(false, 'array out of bounds should error')
}

function TestNegativeIndex() {
  <: "\nTest negative index:\n"
  <: "  NOTE: This may fail\n"

  arr = [10, 20, 30]
  val = arr[-1]  # Negative index

  <: %"  arr[-1] = {val}\n"
  <: "  PASS: negative index test\n"
}

function TestUndefinedVariable() {
  <: "\nTest undefined variable:\n"
  <: "  NOTE: This should fail\n"

  val = nonexistentVar

  <: %"  val = {val}\n"
  assert(false, 'undefined variable should error')
}

function TestNullAccess() {
  <: "\nTest null access:\n"
  <: "  NOTE: This should fail\n"

  obj = null
  val = obj.attr

  <: %"  val = {val}\n"
  assert(false, 'null access should error')
}

function TestTypeMismatch() {
  <: "\nTest type mismatch:\n"
  <: "  NOTE: Behavior depends on implementation\n"

  # String divided by number
  x = "hello" / 5

  <: %"  x = {x}\n"
  <: "  PASS: type mismatch test\n"
}

function TestInfiniteLoopPrevention() {
  <: "\nTest infinite loop prevention:\n"
  <: "  NOTE: Should timeout or break\n"

  # Infinite loop (limited iteration for testing)
  count = 0
  while true {
    count = count + 1
    if count > 1000 {  # Safety break
      <: "  loop stopped at 1000\n"
      break
    }
  }

  <: "  PASS: infinite loop prevention\n"
}

function TestStackOverflow() {
  <: "\nTest stack overflow:\n"
  <: "  NOTE: Should fail for deep recursion\n"

  function recurse(n) {
    if n == 0 {
      return 0
    }
    return recurse(n - 1) + 1
  }

  result = recurse(10000)  # May overflow

  <: %"  result = {result}\n"
  <: "  PASS: stack overflow test\n"
}

<: "=== Runtime Error Tests ===\n"
<: "These tests should FAIL or crash at runtime\n"
<: "They test error detection mechanisms\n"
TestDivisionByZero()
TestArrayOutOfBounds()
TestNegativeIndex()
TestUndefinedVariable()
TestNullAccess()
TestTypeMismatch()
TestInfiniteLoopPrevention()
TestStackOverflow()
<: "\n=== All Tests Completed ===\n"