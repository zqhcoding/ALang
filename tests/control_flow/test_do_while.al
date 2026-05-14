#!al
# Test do-while loop syntax
# NOTE: This keyword is defined in lexer but NOT IMPLEMENTED
# This test is for SYNTAX PARSING only

function test_do_while_syntax() {
  <: "Test do-while syntax:\n"
  <: "  NOTE: This construct is NOT IMPLEMENTED\n"

  # Attempt do-while syntax
  # Expected: execute body once, then check condition
  try_counter = 0
  do {
    try_counter = try_counter + 1
    <: f"    do body execution #{try_counter}\n"
  } while try_counter < 3

  <: f"  after do-while: counter={try_counter}\n"
  <: "  If this runs, syntax parsing works\n"
}

function test_do_while_false_condition() {
  <: "\nTest do-while with false condition:\n"
  <: "  NOTE: This construct is NOT IMPLEMENTED\n"

  # Should execute body at least once
  executed = 0
  do {
    executed = executed + 1
    <: f"    executed once\n"
  } while false

  <: f"  executed count: {executed}\n"
  <: "  If this runs, syntax parsing works\n"
}

function test_nested_do_while() {
  <: "\nTest nested do-while:\n"
  <: "  NOTE: This construct is NOT IMPLEMENTED\n"

  outer = 0
  do {
    inner = 0
    do {
      inner = inner + 1
      <: f"    inner={inner}\n"
    } while inner < 2
    outer = outer + 1
  } while outer < 2

  <: f"  final outer={outer}\n"
  <: "  If this runs, syntax parsing works\n"
}

<: "=== Do-While Tests (Syntax Parsing) ===\n"
<: "These tests verify syntax parsing for unimplemented construct\n"
test_do_while_syntax()
test_do_while_false_condition()
test_nested_do_while()
<: "\n=== All Tests Completed ===\n"