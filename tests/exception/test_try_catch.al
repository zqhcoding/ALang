#!al
# Test try/catch exception handling

function test_basic_try_catch() {
  <: "Test basic try/catch:\n"

  # Basic try-catch: catch an explicit throw
  try {
    throw "hello"
  } catch (e) {
    <: "  caught: "
    <: e
    <: "\n"
  }
}

function test_bare_catch() {
  <: "Test bare catch (no variable):\n"

  try {
    throw "test error"
  } catch {
    <: "  caught without variable\n"
  }
}

function test_catch_runtime_div_zero() {
  <: "Test catching division by zero:\n"

  try {
    x = 10 / 0
    <: "  should not reach here\n"
  } catch (e) {
    <: "  caught division error: "
    <: e
    <: "\n"
  }
}

function test_catch_runtime_type_error() {
  <: "Test catching type mismatch:\n"

  try {
    x = "hello" - 3
  } catch (e) {
    <: "  caught type error: "
    <: e
    <: "\n"
  }
}

function test_try_no_exception() {
  <: "Test try block with no exception:\n"

  result = 0
  try {
    result = 42
  } catch (e) {
    result = -1
  }
  <: "  result = "
  <: result
  <: "\n"
}

function test_nested_try_catch() {
  <: "Test nested try/catch:\n"

  outer_result = "none"
  inner_result = "none"
  try {
    try {
      throw "inner error"
    } catch (e) {
      inner_result = e
    }
    throw "outer error"
  } catch (e) {
    outer_result = e
  }
  <: "  inner: "
  <: inner_result
  <: "\n"
  <: "  outer: "
  <: outer_result
  <: "\n"
}

function test_exception_in_function() {
  <: "Test exception propagating through function:\n"

  function risky() {
    throw "function error"
  }

  caught = "none"
  try {
    risky()
  } catch (e) {
    caught = e
  }
  <: "  caught: "
  <: caught
  <: "\n"
}

function test_catch_dict_key_error() {
  <: "Test catching dict key not found:\n"

  d = dict("name", "alice", "age", 30)
  result = void
  try {
    result = d["missing_key"]
  } catch (e) {
    <: "  caught key error: "
    <: e
    <: "\n"
  }
}

function test_catch_array_index_error() {
  <: "Test catching array out of bounds:\n"

  arr = [1, 2, 3]
  result = void
  try {
    result = arr[10]
  } catch (e) {
    <: "  caught index error: "
    <: e
    <: "\n"
  }
}

<: "=== Try/Catch Tests ===\n"
test_basic_try_catch()
test_bare_catch()
test_catch_runtime_div_zero()
test_catch_runtime_type_error()
test_try_no_exception()
test_nested_try_catch()
test_exception_in_function()
test_catch_dict_key_error()
test_catch_array_index_error()
<: "\n=== All Try/Catch Tests Completed ===\n"