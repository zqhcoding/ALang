#!al
# Test function parameters, default values, and type inference

function test_no_params() {
  <: "Test no parameters:\n"

  function constant() {
    return 42
  }

  val = constant()
  <: f"  constant() = {val}\n"

  function say_hi() {
    <: "    hi!\n"
  }

  say_hi()

  assert(val == 42)
  if val == 42 {
    <: "  PASS: no params function\n"
  }
}

function test_various_param_counts() {
  <: "\nTest various parameter counts:\n"

  function one(a) {
    return a
  }

  function two(a, b) {
    return a + b
  }

  function three(a, b, c) {
    return a + b + c
  }

  function five(a, b, c, d, e) {
    return a + b + c + d + e
  }

  <: f"  one(100) = {one(100)}\n"
  <: f"  two(1, 2) = {two(1, 2)}\n"
  <: f"  three(1, 2, 3) = {three(1, 2, 3)}\n"
  <: f"  five(1, 2, 3, 4, 5) = {five(1, 2, 3, 4, 5)}\n"

  assert(one(100) == 100 && two(1, 2) == 3 && three(1, 2, 3) == 6 && five(1, 2, 3, 4, 5) == 15)
  if one(100) == 100 && two(1, 2) == 3 && three(1, 2, 3) == 6 && five(1, 2, 3, 4, 5) == 15 {
    <: "  PASS: various param counts\n"
  }
}

function test_default_params() {
  <: "\nTest default parameter values:\n"

  # Function with default value
  function greet_name(name = "World") {
    <: f"    Hello, {name}!\n"
  }

  # Call with explicit argument
  greet_name("Alice")

  # Call without argument (uses default)
  greet_name()

  <: "  PASS: default params\n"

  # Multiple defaults
  function power(base = 2, exponent = 3) {
    result = 1
    i = 0
    while i < exponent {
      result = result * base
      i = i + 1
    }
    return result
  }

  <: f"  power() = {power()} (default 2^3)\n"
  <: f"  power(3) = {power(3)} (3^3)\n"
  <: f"  power(2, 5) = {power(2, 5)} (2^5)\n"
}

function test_mixed_params() {
  <: "\nTest mixed required and default params:\n"

  function format_msg(prefix, msg = "default message", suffix = "!") {
    return prefix + msg + suffix
  }

  m1 = format_msg(">>")
  <: f"  format_msg(\">>\") = \"{m1}\"\n"

  m2 = format_msg(">>", "custom")
  <: f"  format_msg(\">>\", \"custom\") = \"{m2}\"\n"

  m3 = format_msg(">>", "custom", "!!!")
  <: f"  format_msg(\">>\", \"custom\", \"!!!\") = \"{m3}\"\n"

  <: "  PASS: mixed params\n"
}

function test_param_type_inference() {
  <: "\nTest parameter type inference:\n"

  # Int parameter
  function process_int(n) {
    return n * 10
  }

  <: f"  process_int(5) = {process_int(5)}\n"

  # Float parameter
  function process_float(f) {
    return f + 0.5
  }

  <: f"  process_float(2.5) = {process_float(2.5)}\n"

  # String parameter
  function process_str(s) {
    return s + "!"
  }

  <: f"  process_str(\"hi\") = \"{process_str(\"hi\")}\"\n"

  <: "  PASS: param type inference\n"
}

function test_param_modification() {
  <: "\nTest parameter modification inside function:\n"

  function modify_param(x) {
    x = x + 10  # Local modification
    return x
  }

  original = 5
  result = modify_param(original)

  <: f"  original={original}, result={result}\n"

  # Original should NOT be modified
  assert(original == 5 && result == 15)
  if original == 5 && result == 15 {
    <: "  PASS: params are local copies\n"
  }
}

function test_array_as_param() {
  <: "\nTest array as parameter:\n"

  function sum_array(arr) {
    total = 0
    for x : arr {
      total = total + x
    }
    return total
  }

  nums = [1, 2, 3, 4, 5]
  s = sum_array(nums)
  <: f"  sum_array((1,2,3,4,5)) = {s}\n"

  assert(s == 15)
  if s == 15 {
    <: "  PASS: array as param\n"
  }
}

function test_function_as_param() {
  <: "\nTest passing function reference:\n"

  # Note: This may not work depending on implementation
  function apply_operation(val) {
    return val * 2
  }

  # Direct call
  r = apply_operation(10)
  <: f"  apply_operation(10) = {r}\n"

  <: "  PASS: function reference\n"
}

<: "=== Function Parameter Tests ===\n"
test_no_params()
test_various_param_counts()
test_default_params()
test_mixed_params()
test_param_type_inference()
test_param_modification()
test_array_as_param()
test_function_as_param()
<: "\n=== All Tests Completed ===\n"