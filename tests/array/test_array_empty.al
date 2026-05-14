#!al
# Test empty array syntax ()

function test_empty_array() {
  <: "Test empty array:\n"

  # Empty array literal
  empty = ()
  <: f"  empty = {empty}\n"
  <: f"  empty.len() = {empty.len()}\n"

  if empty.len() == 0 {
    <: "  PASS: empty array\n"
  }
}

function test_empty_array_iteration() {
  <: "\nTest iteration over empty array:\n"

  empty_arr = ()
  count = 0

  for x : empty_arr {
    count = count + 1
  }

  <: f"  iterations over empty: {count}\n"

  if count == 0 {
    <: "  PASS: empty array iteration\n"
  }
}

function test_empty_array_methods() {
  <: "\nTest methods on empty array:\n"

  empty = ()
  <: f"  len() = {empty.len()}\n"

  # These methods should work or return empty/false
  <: f"  empty array is empty\n"

  if empty.len() == 0 {
    <: "  PASS: empty array methods\n"
  }
}

function test_empty_vs_none() {
  <: "\nTest empty array vs undefined:\n"

  empty = ()
  <: f"  empty.len() = {empty.len()}\n"

  # Empty is valid, not undefined
  if empty.len() == 0 {
    <: "  PASS: empty is valid\n"
  }
}

function test_empty_array_as_param() {
  <: "\nTest empty array as parameter:\n"

  function process(arr) {
    if arr.len() == 0 {
      return "empty"
    }
    return "not empty"
  }

  result = process(())
  <: f"  process(()) = \"{result}\"\n"

  if result == "empty" {
    <: "  PASS: empty array as param\n"
  }
}

function test_empty_array_condition() {
  <: "\nTest empty array in condition:\n"

  empty = ()

  if empty.len() == 0 {
    <: "  PASS: empty array condition\n"
  } else {
    <: "  FAIL: empty should have len 0\n"
  }
}

<: "=== Empty Array Tests ===\n"
test_empty_array()
test_empty_array_iteration()
test_empty_array_methods()
test_empty_vs_none()
test_empty_array_as_param()
test_empty_array_condition()
<: "\n=== All Tests Completed ===\n"