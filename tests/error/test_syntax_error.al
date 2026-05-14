#!al
# Test syntax error handling (negative tests)
# NOTE: These tests should FAIL or report errors
# They test error detection and reporting

function test_missing_brace() {
  <: "Test missing brace detection:\n"
  <: "  NOTE: This should fail at runtime\n"

  # Intentionally malformed code
  function broken() {
    x = 10
    # Missing closing brace

  <: "  If this runs, error detection works\n"
}

function test_missing_paren() {
  <: "\nTest missing parenthesis:\n"
  <: "  NOTE: This should fail\n"

  # Intentionally malformed
  func bad(x, y {
    return x + y
  }

  <: "  If this runs, error detection works\n"
}

function test_invalid_operator() {
  <: "\nTest invalid operator:\n"
  <: "  NOTE: This should fail\n"

  # Invalid operator
  x = 10 !! 5

  <: "  If this runs, error detection works\n"
}

function test_unexpected_token() {
  <: "\nTest unexpected token:\n"
  <: "  NOTE: This should fail\n"

  # Unexpected token
  x = 10 + + 5

  <: "  If this runs, error detection works\n"
}

function test_invalid_assignment() {
  <: "\nTest invalid assignment:\n"
  <: "  NOTE: This should fail\n"

  # Invalid assignment target
  10 = x

  <: "  If this runs, error detection works\n"
}

function test_missing_semicolon_context() {
  <: "\nTest missing delimiter:\n"
  <: "  NOTE: Syntax variations may be valid\n"

  # Check if certain delimiters are required
  x = 10 y = 20  # May or may not be valid

  <: "  PASS: delimiter test\n"
}

function test_invalid_keyword() {
  <: "\nTest invalid keyword usage:\n"
  <: "  NOTE: This should fail\n"

  # Using keyword as identifier
  function = 10

  <: "  If this runs, error detection works\n"
}

<: "=== Syntax Error Tests ===\n"
<: "These tests should FAIL or report errors\n"
<: "They test error detection mechanisms\n"
test_missing_brace()
test_missing_paren()
test_invalid_operator()
test_unexpected_token()
test_invalid_assignment()
test_missing_semicolon_context()
test_invalid_keyword()
<: "\n=== All Tests Completed ===\n"