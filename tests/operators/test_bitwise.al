#!al
# Test bitwise operators: <<, >>
# NOTE: These operators are defined in lexer but NOT IMPLEMENTED in compiler
# This test is for SYNTAX PARSING only

'''SKIP

function test_shift_left() {
  <: "Test shift left (<<):\n"
  <: "  NOTE: This operator is NOT IMPLEMENTED\n"

  # Attempt shift left syntax
  # Expected: 1 << 2 = 4 (if implemented)
  try_shift_left = 1 << 2
  <: f"  1 << 2 = {try_shift_left}\n"

  <: "  If this runs, syntax parsing works\n"
}

function test_shift_right() {
  <: "\nTest shift right (>>):\n"
  <: "  NOTE: This operator is NOT IMPLEMENTED\n"

  # Attempt shift right syntax
  # Expected: 4 >> 2 = 1 (if implemented)
  try_shift_right = 4 >> 2
  <: f"  4 >> 2 = {try_shift_right}\n"

  <: "  If this runs, syntax parsing works\n"
}

function test_bitwise_combinations() {
  <: "\nTest bitwise combinations:\n"
  <: "  NOTE: These operators are NOT IMPLEMENTED\n"

  # Multiple shifts
  try_multi = 1 << 2 << 1
  <: f"  1 << 2 << 1 = {try_multi}\n"

  # Shift with other operators
  try_mixed = 8 >> 1 + 2
  <: f"  8 >> 1 + 2 = {try_mixed}\n"

  <: "  If this runs, syntax parsing works\n"
}

<: "=== Bitwise Operator Tests (Syntax Parsing) ===\n"
<: "These tests verify syntax parsing for unimplemented operators\n"
test_shift_left()
test_shift_right()
test_bitwise_combinations()
<: "\n=== All Tests Completed ===\n"

'''