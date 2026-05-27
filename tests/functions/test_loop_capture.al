#!al
# Test loop variable capture semantics

function test_loop_var_after_loop() {
  <: "Test loop variable after loop completes:\n"

  for i : [0, 1, 2, 3, 4] {
    <: %"  in loop: i = {i}\n"
  }

  <: %"  after loop: i = {i}\n"

  assert(i == 4)
  if i == 4 {
    <: "  PASS: loop variable has final value after loop\n"
  }
}

function test_nested_loop_vars() {
  <: "\nTest nested loop variables:\n"

  for i : [0, 1, 2] {
    for j : [0, 1, 2] {
      <: %"  i={i}, j={j}\n"
    }
  }

  <: %"  after loops: i={i}, j={j}\n"

  assert(i == 2 && j == 2)
  if i == 2 && j == 2 {
    <: "  PASS: nested loop variables have final values\n"
  }
}

function test_closure_in_loop() {
  <: "\nTest closure inside loop:\n"

  for i : [0, 1, 2] {
    function get_val() {
      return i
    }
    val = get_val()
    <: %"  loop iteration {i}: get_val() = {val}\n"
  }

  <: %"  after loop: i = {i}\n"

  # Define closure after loop that captures final i
  function get_final_i() {
    return i
  }

  result = get_final_i()
  <: %"  closure defined after loop returns: {result}\n"

  assert(result == 2)
  if result == 2 {
    <: "  PASS: closure captures final loop value\n"
  }
}

<: "=== Loop Variable Capture Tests ===\n"
test_loop_var_after_loop()
test_nested_loop_vars()
test_closure_in_loop()
<: "\n=== All Tests Completed ===\n"