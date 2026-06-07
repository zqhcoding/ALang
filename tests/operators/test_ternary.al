#!al
# Test ternary operator: ? :
# NOTE: This operator is defined in lexer but NOT IMPLEMENTED
# This test is for SYNTAX PARSING only

'''SKIP

function TestBasicTernary() {
  <: "Test basic ternary operator (? :):\n"
  <: "  NOTE: This operator is NOT IMPLEMENTED\n"

  # Attempt ternary syntax
  # Expected: 10 if true, else 20
  tryTernary1 = true ? 10 : 20
  <: %"  true ? 10 : 20 = {tryTernary1}\n"

  # Expected: 20 if false, else 10
  tryTernary2 = false ? 10 : 20
  <: %"  false ? 10 : 20 = {tryTernary2}\n"

  <: "  If this runs, syntax parsing works\n"
}

function TestTernaryWithExpression() {
  <: "\nTest ternary with expressions:\n"
  <: "  NOTE: This operator is NOT IMPLEMENTED\n"

  # Expression in condition
  x = 5
  tryExpr = x > 3 ? 100 : 200
  <: %"  x=5, x>3 ? 100 : 200 = {tryExpr}\n"

  # Expression in values
  a = 10
  b = 20
  tryVal = true ? a + b : a - b
  <: %"  true ? a+b : a-b = {tryVal}\n"

  <: "  If this runs, syntax parsing works\n"
}

function TestNestedTernary() {
  <: "\nTest nested ternary:\n"
  <: "  NOTE: This operator is NOT IMPLEMENTED\n"

  # Nested ternary
  val = 15
  tryNested = val < 10 ? 1 : val < 20 ? 2 : 3
  <: %"  val=15, val<10?1:val<20?2:3 = {tryNested}\n"

  <: "  If this runs, syntax parsing works\n"
}

function TestTernaryInStatement() {
  <: "\nTest ternary in statement context:\n"
  <: "  NOTE: This operator is NOT IMPLEMENTED\n"

  # Ternary result assigned
  result = 5 > 3 ? "yes" : "no"
  <: %"  5 > 3 ? \"yes\" : \"no\" = {result}\n"

  # Ternary in output
  <: "  Inline ternary: "
  <: 10 > 5 ? "greater" : "less or equal"
  <: "\n"

  <: "  If this runs, syntax parsing works\n"
}

<: "=== Ternary Operator Tests (Syntax Parsing) ===\n"
<: "These tests verify syntax parsing for unimplemented operator\n"
TestBasicTernary()
TestTernaryWithExpression()
TestNestedTernary()
TestTernaryInStatement()
<: "\n=== All Tests Completed ===\n"

'''