#!al
# Test function return values

function test_single_return() {
  <: "Test single return statement:\n"

  function get_value() {
    return 42
  }

  v = get_value()
  <: f"  get_value() = {v}\n"

  assert(v == 42)
  if v == 42 {
    <: "  PASS: single return\n"
  }
}

function test_early_return() {
  <: "\nTest early return:\n"

  function check_positive(n) {
    if n < 0 {
      return false
    }
    return true
  }

  <: f"  check_positive(5) = {check_positive(5)}\n"
  <: f"  check_positive(-3) = {check_positive(-3)}\n"

  assert(check_positive(5) && not check_positive(-3))
  if check_positive(5) && not check_positive(-3) {
    <: "  PASS: early return\n"
  }
}

function test_multiple_return_paths() {
  <: "\nTest multiple return paths:\n"

  function classify(n) {
    if n < 0 {
      return "negative"
    } else if n == 0 {
      return "zero"
    } else if n < 10 {
      return "small"
    } else {
      return "large"
    }
  }

  <: f"  classify(-5) = \"{classify(-5)}\"\n"
  <: f"  classify(0) = \"{classify(0)}\"\n"
  <: f"  classify(5) = \"{classify(5)}\"\n"
  <: f"  classify(100) = \"{classify(100)}\"\n"

  assert(classify(-5) == "negative" && classify(0) == "zero" && classify(5) == "small" && classify(100) == "large")
  if classify(-5) == "negative" && classify(0) == "zero" && classify(5) == "small" && classify(100) == "large" {
    <: "  PASS: multiple return paths\n"
  }
}

function test_return_expression() {
  <: "\nTest return with complex expression:\n"

  function compute(a, b, c) {
    return (a + b) * c - a / b
  }

  result = compute(10, 5, 3)
  <: f"  compute(10, 5, 3) = {result}\n"

  # (10+5)*3 - 10/5 = 45 - 2 = 43
  assert(result == 43)
  if result == 43 {
    <: "  PASS: return expression\n"
  }
}

function test_return_in_loop() {
  <: "\nTest return inside loop:\n"

  function find_first(arr, target) {
    for x : arr {
      if x == target {
        return x
      }
    }
    return -1  # Not found
  }

  arr = [10, 20, 30, 40, 50]

  <: f"  find_first(arr, 30) = {find_first(arr, 30)}\n"
  <: f"  find_first(arr, 25) = {find_first(arr, 25)}\n"

  assert(find_first(arr, 30) == 30 && find_first(arr, 25) == -1)
  if find_first(arr, 30) == 30 && find_first(arr, 25) == -1 {
    <: "  PASS: return in loop\n"
  }
}

function test_no_return_value() {
  <: "\nTest function without return value:\n"

  function do_something(x) {
    <: f"    processing {x}\n"
    # No return statement
  }

  do_something(100)

  <: "  PASS: function without return\n"
}

function test_return_void_explicit() {
  <: "\nTest explicit void return:\n"

  function void_func(x) {
    <: f"    value: {x}\n"
    return  # Explicit void return
  }

  void_func(50)

  <: "  PASS: explicit void return\n"
}

function test_return_different_types() {
  <: "\nTest returning different types:\n"

  function return_int() {
    return 100
  }

  function return_float() {
    return 3.14159
  }

  function return_str() {
    return "hello"
  }

  function return_bool() {
    return true
  }

  <: f"  int: {return_int()}\n"
  <: f"  float: {return_float()}\n"
  <: f"  str: {return_str()}\n"
  <: f"  bool: {return_bool()}\n"

  <: "  PASS: return different types\n"
}

function test_nested_return() {
  <: "\nTest nested function return:\n"

  function outer(x) {
    function inner(y) {
      return y * 2
    }
    return inner(x) + 10
  }

  r = outer(5)
  <: f"  outer(5) = {r}\n"

  # inner(5)*2 = 10, +10 = 20
  assert(r == 20)
  if r == 20 {
    <: "  PASS: nested return\n"
  }
}

<: "=== Function Return Tests ===\n"
test_single_return()
test_early_return()
test_multiple_return_paths()
test_return_expression()
test_return_in_loop()
test_no_return_value()
test_return_void_explicit()
test_return_different_types()
test_nested_return()
<: "\n=== All Tests Completed ===\n"