#!al
# Test throw statement

function test_throw_string() {
  <: "Test throw string:\n"

  try {
    throw "error message"
  } catch (e) {
    <: "  caught: "
    <: e
    <: "\n"
  }
}

function test_throw_int() {
  <: "Test throw integer:\n"

  try {
    throw 42
  } catch (e) {
    <: "  caught int: "
    <: e
    <: "\n"
  }
}

function test_throw_expression() {
  <: "Test throw expression:\n"

  try {
    throw %"invalid value: {5 + 3}"
  } catch (e) {
    <: "  caught: "
    <: e
    <: "\n"
  }
}

function test_throw_in_loop() {
  <: "Test throw in loop:\n"

  function find_item(arr, target) {
    for x : arr {
      if x == target {
        return x
      }
    }
    throw "not found"
  }

  result = void
  try {
    result = find_item([1, 2, 3], 5)
  } catch (e) {
    <: "  caught: "
    <: e
    <: "\n"
  }
}

function test_throw_in_function() {
  <: "Test throw in nested function:\n"

  function inner() {
    throw "inner error"
  }

  function outer() {
    inner()
  }

  caught = "none"
  try {
    outer()
  } catch (e) {
    caught = e
  }
  <: "  caught: "
  <: caught
    <: "\n"
}

function test_throw_bool() {
  <: "Test throw boolean:\n"

  try {
    throw false
  } catch (e) {
    <: "  caught: "
    <: e
    <: "\n"
  }
}

<: "=== Throw Tests ===\n"
test_throw_string()
test_throw_int()
test_throw_expression()
test_throw_in_loop()
test_throw_in_function()
test_throw_bool()
<: "\n=== All Throw Tests Completed ===\n"