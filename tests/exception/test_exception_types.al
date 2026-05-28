#!al
# Test exception handling with various thrown types
# Currently supports: catch (var), bare catch, throw expr
# Type-specific catch, multiple catch, finally not yet supported

function test_catch_string_exception() {
  <: "Test catching string exception:\n"

  try {
    throw "string error"
  } catch (e) {
    <: "  caught string: "
    <: e
    <: "\n"
  }
}

function test_catch_int_exception() {
  <: "Test catching integer exception:\n"

  try {
    throw 404
  } catch (e) {
    <: "  caught int: "
    <: e
    <: "\n"
  }
}

function test_catch_bool_exception() {
  <: "Test catching boolean exception:\n"

  try {
    throw false
  } catch (e) {
    <: "  caught bool: "
    <: e
    <: "\n"
  }
}

function test_exception_with_condition() {
  <: "Test exception with condition in catch:\n"

  try {
    throw "not found"
  } catch (e) {
    if e == "not found" {
      <: "  not found handler\n"
    } else {
      <: "  other error handler\n"
    }
  }
}

function test_exception_value_comparison() {
  <: "Test comparing caught exception value:\n"

  result = "none"
  try {
    throw 42
  } catch (e) {
    if e == 42 {
      result = "matched"
    } else {
      result = "no match"
    }
  }
  <: "  result: "
  <: result
  <: "\n"
}

function test_catch_runtime_void_access() {
  <: "Test catching runtime error (uninitialized var):\n"

  try {
    x : int
    y = x + 1
  } catch (e) {
    <: "  caught: "
    <: e
    <: "\n"
  }
}

<: "=== Exception Type Tests ===\n"
test_catch_string_exception()
test_catch_int_exception()
test_catch_bool_exception()
test_exception_with_condition()
test_exception_value_comparison()
test_catch_runtime_void_access()
<: "\n=== All Exception Type Tests Completed ===\n"