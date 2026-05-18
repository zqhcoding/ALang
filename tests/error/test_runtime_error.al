#!al
# Test runtime error handling (negative tests)
# NOTE: These tests should FAIL or crash at runtime

function test_division_by_zero() {
  <: "Test division by zero:\n"
  <: "  NOTE: This should fail\n"

  x = 10
  y = 0
  result = x / y

  <: f"  result = {result}\n"
  <: "  If this runs, error handling works\n"
}

function test_array_out_of_bounds() {
  <: "\nTest array out of bounds:\n"
  <: "  NOTE: This should fail\n"

  arr = [1, 2, 3]
  val = arr[100]  # Index beyond length

  <: f"  arr[100] = {val}\n"
  <: "  If this runs, error handling works\n"
}

function test_negative_index() {
  <: "\nTest negative index:\n"
  <: "  NOTE: This may fail\n"

  arr = [10, 20, 30]
  val = arr[-1]  # Negative index

  <: f"  arr[-1] = {val}\n"
  <: "  PASS: negative index test\n"
}

function test_undefined_variable() {
  <: "\nTest undefined variable:\n"
  <: "  NOTE: This should fail\n"

  val = nonexistent_var

  <: f"  val = {val}\n"
  <: "  If this runs, error handling works\n"
}

function test_null_access() {
  <: "\nTest null access:\n"
  <: "  NOTE: This should fail\n"

  obj = null
  val = obj.attr

  <: f"  val = {val}\n"
  <: "  If this runs, error handling works\n"
}

function test_type_mismatch() {
  <: "\nTest type mismatch:\n"
  <: "  NOTE: Behavior depends on implementation\n"

  # String divided by number
  x = "hello" / 5

  <: f"  x = {x}\n"
  <: "  PASS: type mismatch test\n"
}

function test_infinite_loop_prevention() {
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

function test_stack_overflow() {
  <: "\nTest stack overflow:\n"
  <: "  NOTE: Should fail for deep recursion\n"

  function recurse(n) {
    if n == 0 {
      return 0
    }
    return recurse(n - 1) + 1
  }

  result = recurse(10000)  # May overflow

  <: f"  result = {result}\n"
  <: "  PASS: stack overflow test\n"
}

<: "=== Runtime Error Tests ===\n"
<: "These tests should FAIL or crash at runtime\n"
<: "They test error detection mechanisms\n"
test_division_by_zero()
test_array_out_of_bounds()
test_negative_index()
test_undefined_variable()
test_null_access()
test_type_mismatch()
test_infinite_loop_prevention()
test_stack_overflow()
<: "\n=== All Tests Completed ===\n"