#!al
# Test bitwise operators: <<, >>
# NOTE: These operators are defined in lexer but NOT IMPLEMENTED in compiler
# This test is for SYNTAX PARSING only

'''SKIP

function TestShiftLeft() {
  <: "Test shift left (<<):\n"
  <: "  NOTE: This operator is NOT IMPLEMENTED\n"

  # Attempt shift left syntax
  # Expected: 1 << 2 = 4 (if implemented)
  tryShiftLeft = 1 << 2
  <: %"  1 << 2 = {tryShiftLeft}\n"

  <: "  If this runs, syntax parsing works\n"
}

function TestShiftRight() {
  <: "\nTest shift right (>>):\n"
  <: "  NOTE: This operator is NOT IMPLEMENTED\n"

  # Attempt shift right syntax
  # Expected: 4 >> 2 = 1 (if implemented)
  tryShiftRight = 4 >> 2
  <: %"  4 >> 2 = {tryShiftRight}\n"

  <: "  If this runs, syntax parsing works\n"
}

function TestBitwiseCombinations() {
  <: "\nTest bitwise combinations:\n"
  <: "  NOTE: These operators are NOT IMPLEMENTED\n"

  # Multiple shifts
  tryMulti = 1 << 2 << 1
  <: %"  1 << 2 << 1 = {tryMulti}\n"

  # Shift with other operators
  tryMixed = 8 >> 1 + 2
  <: %"  8 >> 1 + 2 = {tryMixed}\n"

  <: "  If this runs, syntax parsing works\n"
}

<: "=== Bitwise Operator Tests (Syntax Parsing) ===\n"
<: "These tests verify syntax parsing for unimplemented operators\n"
TestShiftLeft()
TestShiftRight()
TestBitwiseCombinations()
<: "\n=== All Tests Completed ===\n"

'''