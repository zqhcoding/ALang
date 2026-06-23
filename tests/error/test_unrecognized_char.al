#!al
# Test unrecognized character error handling (negative test)
# NOTE: This test should FAIL or report errors

function TestAtSign() {
  <: "Test @ sign detection:\n"
  <: "  NOTE: This should fail with unrecognized character '@'\n"

  x = 1 @ 2

  assert(false, 'lexer should reject @ sign')
}

function TestBacktick() {
  <: "\nTest backtick detection:\n"
  <: "  NOTE: This should fail with unrecognized character '`'\n"

  x = `hello`

  assert(false, 'lexer should reject backtick')
}

<: "=== Unrecognized Character Tests ===\n"
<: "These tests should FAIL or report errors\n"
<: "They test error detection for unrecognized characters\n"
TestAtSign()
TestBacktick()
<: "\n=== All Tests Completed ===\n"
