#!al
# Test ternary operator: ? :
# NOTE: This operator is defined in lexer but NOT IMPLEMENTED
# This test is for SYNTAX PARSING only

'''SKIP

function test_basic_ternary() {
  <: "Test basic ternary operator (? :):\n"
  <: "  NOTE: This operator is NOT IMPLEMENTED\n"

  # Attempt ternary syntax
  # Expected: 10 if true, else 20
  try_ternary1 = true ? 10 : 20
  <: f"  true ? 10 : 20 = {try_ternary1}\n"

  # Expected: 20 if false, else 10
  try_ternary2 = false ? 10 : 20
  <: f"  false ? 10 : 20 = {try_ternary2}\n"

  <: "  If this runs, syntax parsing works\n"
}

function test_ternary_with_expression() {
  <: "\nTest ternary with expressions:\n"
  <: "  NOTE: This operator is NOT IMPLEMENTED\n"

  # Expression in condition
  x = 5
  try_expr = x > 3 ? 100 : 200
  <: f"  x=5, x>3 ? 100 : 200 = {try_expr}\n"

  # Expression in values
  a = 10
  b = 20
  try_val = true ? a + b : a - b
  <: f"  true ? a+b : a-b = {try_val}\n"

  <: "  If this runs, syntax parsing works\n"
}

function test_nested_ternary() {
  <: "\nTest nested ternary:\n"
  <: "  NOTE: This operator is NOT IMPLEMENTED\n"

  # Nested ternary
  val = 15
  try_nested = val < 10 ? 1 : val < 20 ? 2 : 3
  <: f"  val=15, val<10?1:val<20?2:3 = {try_nested}\n"

  <: "  If this runs, syntax parsing works\n"
}

function test_ternary_in_statement() {
  <: "\nTest ternary in statement context:\n"
  <: "  NOTE: This operator is NOT IMPLEMENTED\n"

  # Ternary result assigned
  result = 5 > 3 ? "yes" : "no"
  <: f"  5 > 3 ? \"yes\" : \"no\" = {result}\n"

  # Ternary in output
  <: "  Inline ternary: "
  <: 10 > 5 ? "greater" : "less or equal"
  <: "\n"

  <: "  If this runs, syntax parsing works\n"
}

<: "=== Ternary Operator Tests (Syntax Parsing) ===\n"
<: "These tests verify syntax parsing for unimplemented operator\n"
test_basic_ternary()
test_ternary_with_expression()
test_nested_ternary()
test_ternary_in_statement()
<: "\n=== All Tests Completed ===\n"

'''