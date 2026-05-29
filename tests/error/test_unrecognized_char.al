#!al
# Test unrecognized character error handling (negative test)
# NOTE: This test should FAIL or report errors

function test_at_sign() {
  <: "Test @ sign detection:\n"
  <: "  NOTE: This should fail with unrecognized character '@'\n"

  x = 1 @ 2

  <: "  If this runs, error detection works\n"
}

function test_backtick() {
  <: "\nTest backtick detection:\n"
  <: "  NOTE: This should fail with unrecognized character '`'\n"

  x = `hello`

  <: "  If this runs, error detection works\n"
}

<: "=== Unrecognized Character Tests ===\n"
<: "These tests should FAIL or report errors\n"
<: "They test error detection for unrecognized characters\n"
test_at_sign()
test_backtick()
<: "\n=== All Tests Completed ===\n"
