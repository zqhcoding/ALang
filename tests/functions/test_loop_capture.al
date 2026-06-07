#!al
# Test loop variable capture semantics

function TestLoopVarAfterLoop() {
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

function TestNestedLoopVars() {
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

function TestClosureInLoop() {
  <: "\nTest closure inside loop:\n"

  for i : [0, 1, 2] {
    function GetVal() {
      return i
    }
    val = GetVal()
    <: %"  loop iteration {i}: get_val() = {val}\n"
  }

  <: %"  after loop: i = {i}\n"

  # Define closure after loop that captures final i
  function GetFinalI() {
    return i
  }

  result = GetFinalI()
  <: %"  closure defined after loop returns: {result}\n"

  assert(result == 2)
  if result == 2 {
    <: "  PASS: closure captures final loop value\n"
  }
}

<: "=== Loop Variable Capture Tests ===\n"
TestLoopVarAfterLoop()
TestNestedLoopVars()
TestClosureInLoop()
<: "\n=== All Tests Completed ===\n"