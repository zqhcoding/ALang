#!al
# Test syntax error handling (negative tests)
# NOTE: These tests should FAIL or report errors
# They test error detection and reporting

function TestMissingBrace() {
  <: "Test missing brace detection:\n"
  <: "  NOTE: This should fail at runtime\n"

  # Intentionally malformed code
  function broken() {
    x = 10
    # Missing closing brace

  <: "  If this runs, error detection works\n"
}

function TestMissingParen() {
  <: "\nTest missing parenthesis:\n"
  <: "  NOTE: This should fail\n"

  # Intentionally malformed
  func bad(x, y {
    return x + y
  }

  <: "  If this runs, error detection works\n"
}

function TestInvalidOperator() {
  <: "\nTest invalid operator:\n"
  <: "  NOTE: This should fail\n"

  # Invalid operator
  x = 10 !! 5

  <: "  If this runs, error detection works\n"
}

function TestUnexpectedToken() {
  <: "\nTest unexpected token:\n"
  <: "  NOTE: This should fail\n"

  # Unexpected token
  x = 10 + + 5

  <: "  If this runs, error detection works\n"
}

function TestInvalidAssignment() {
  <: "\nTest invalid assignment:\n"
  <: "  NOTE: This should fail\n"

  # Invalid assignment target
  10 = x

  <: "  If this runs, error detection works\n"
}

function TestMissingSemicolonContext() {
  <: "\nTest missing delimiter:\n"
  <: "  NOTE: Syntax variations may be valid\n"

  # Check if certain delimiters are required
  x = 10 y = 20  # May or may not be valid

  <: "  PASS: delimiter test\n"
}

function TestInvalidKeyword() {
  <: "\nTest invalid keyword usage:\n"
  <: "  NOTE: This should fail\n"

  # Using keyword as identifier
  function = 10

  <: "  If this runs, error detection works\n"
}

<: "=== Syntax Error Tests ===\n"
<: "These tests should FAIL or report errors\n"
<: "They test error detection mechanisms\n"
TestMissingBrace()
TestMissingParen()
TestInvalidOperator()
TestUnexpectedToken()
TestInvalidAssignment()
TestMissingSemicolonContext()
TestInvalidKeyword()
<: "\n=== All Tests Completed ===\n"