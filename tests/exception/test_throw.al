#!al
# Test throw statement syntax
# NOTE: Exception handling is NOT IMPLEMENTED
# This test is for SYNTAX PARSING only

function test_basic_throw() {
  <: "Test basic throw:\n"
  <: "  NOTE: Exception handling NOT IMPLEMENTED\n"

  function check_value(x) {
    if x < 0 {
      throw "negative value"
    }
  }

  <: "  If this runs, syntax parsing works\n"
}

function test_throw_with_message() {
  <: "\nTest throw with message:\n"
  <: "  NOTE: Exception handling NOT IMPLEMENTED\n"

  function validate(name) {
    if name == "" {
      throw "name cannot be empty"
    }
  }

  <: "  If this runs, syntax parsing works\n"
}

function test_throw_expression() {
  <: "\nTest throw expression:\n"
  <: "  NOTE: Exception handling NOT IMPLEMENTED\n"

  function compute(x) {
    if x == 0 {
      throw %"invalid value: {x}"
    }
    return x * 2
  }

  <: "  If this runs, syntax parsing works\n"
}

function test_throw_in_loop() {
  <: "\nTest throw in loop:\n"
  <: "  NOTE: Exception handling NOT IMPLEMENTED\n"

  function find_item(arr, target) {
    for x : arr {
      if x == target {
        return x
      }
    }
    throw "not found"
  }

  <: "  If this runs, syntax parsing works\n"
}

function test_throw_custom_type() {
  <: "\nTest throw custom error type:\n"
  <: "  NOTE: Exception handling NOT IMPLEMENTED\n"

  class CustomError {
    message = ""
    code = 0
  }

  function fail() {
    err = CustomError()
    err.message = "custom error"
    err.code = 500
    throw err
  }

  <: "  If this runs, syntax parsing works\n"
}

function test_throw_rethrow() {
  <: "\nTest rethrow pattern:\n"
  <: "  NOTE: Exception handling NOT IMPLEMENTED\n"

  try {
    risky()
  } catch (e) {
    <: "    log error\n"
    throw e  # Rethrow
  }

  <: "  If this runs, syntax parsing works\n"
}

<: "=== Throw Tests (Syntax Parsing) ===\n"
<: "These tests verify syntax parsing for unimplemented feature\n"
test_basic_throw()
test_throw_with_message()
test_throw_expression()
test_throw_in_loop()
test_throw_custom_type()
test_throw_rethrow()
<: "\n=== All Tests Completed ===\n"