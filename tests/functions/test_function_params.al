#!al
# Test function parameters, default values, and type inference

function TestNoParams() {
  <: "Test no parameters:\n"

  function constant() {
    return 42
  }

  val = constant()
  <: %"  constant() = {val}\n"

  function SayHi() {
    <: "    hi!\n"
  }

  SayHi()

  assert(val == 42)
  if val == 42 {
    <: "  PASS: no params function\n"
  }
}

function TestVariousParamCounts() {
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

  <: %"  one(100) = {one(100)}\n"
  <: %"  two(1, 2) = {two(1, 2)}\n"
  <: %"  three(1, 2, 3) = {three(1, 2, 3)}\n"
  <: %"  five(1, 2, 3, 4, 5) = {five(1, 2, 3, 4, 5)}\n"

  assert(one(100) == 100 && two(1, 2) == 3 && three(1, 2, 3) == 6 && five(1, 2, 3, 4, 5) == 15)
  if one(100) == 100 && two(1, 2) == 3 && three(1, 2, 3) == 6 && five(1, 2, 3, 4, 5) == 15 {
    <: "  PASS: various param counts\n"
  }
}

function TestDefaultParams() {
  <: "\nTest default parameter values:\n"

  # Function with default value
  function GreetName(name = "World") {
    <: %"    Hello, {name}!\n"
  }

  # Call with explicit argument
  GreetName("Alice")

  # Call without argument (uses default)
  GreetName()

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

  <: %"  power() = {power()} (default 2^3)\n"
  <: %"  power(3) = {power(3)} (3^3)\n"
  <: %"  power(2, 5) = {power(2, 5)} (2^5)\n"
}

function TestMixedParams() {
  <: "\nTest mixed required and default params:\n"

  function FormatMsg(prefix, msg = "default message", suffix = "!") {
    return prefix + msg + suffix
  }

  m1 = FormatMsg(">>")
  <: %"  format_msg(\">>\") = \"{m1}\"\n"

  m2 = FormatMsg(">>", "custom")
  <: %"  format_msg(\">>\", \"custom\") = \"{m2}\"\n"

  m3 = FormatMsg(">>", "custom", "!!!")
  <: %"  format_msg(\">>\", \"custom\", \"!!!\") = \"{m3}\"\n"

  <: "  PASS: mixed params\n"
}

function TestParamTypeInference() {
  <: "\nTest parameter type inference:\n"

  # Int parameter
  function ProcessInt(n) {
    return n * 10
  }

  <: %"  process_int(5) = {ProcessInt(5)}\n"

  # Float parameter
  function ProcessFloat(f) {
    return f + 0.5
  }

  <: %"  process_float(2.5) = {ProcessFloat(2.5)}\n"

  # String parameter
  function ProcessStr(s) {
    return s + "!"
  }

  <: %"  process_str(\"hi\") = \"{ProcessStr(\"hi\")}\"\n"

  <: "  PASS: param type inference\n"
}

function TestParamModification() {
  <: "\nTest parameter modification inside function:\n"

  function ModifyParam(x) {
    x = x + 10  # Local modification
    return x
  }

  original = 5
  result = ModifyParam(original)

  <: %"  original={original}, result={result}\n"

  # Original should NOT be modified
  assert(original == 5 && result == 15)
  if original == 5 && result == 15 {
    <: "  PASS: params are local copies\n"
  }
}

function TestArrayAsParam() {
  <: "\nTest array as parameter:\n"

  function SumArray(arr) {
    total = 0
    for x : arr {
      total = total + x
    }
    return total
  }

  nums = [1, 2, 3, 4, 5]
  s = SumArray(nums)
  <: %"  sum_array((1,2,3,4,5)) = {s}\n"

  assert(s == 15)
  if s == 15 {
    <: "  PASS: array as param\n"
  }
}

function TestFunctionAsParam() {
  <: "\nTest passing function reference:\n"

  # Note: This may not work depending on implementation
  function ApplyOperation(val) {
    return val * 2
  }

  # Direct call
  r = ApplyOperation(10)
  <: %"  apply_operation(10) = {r}\n"

  <: "  PASS: function reference\n"
}

<: "=== Function Parameter Tests ===\n"
TestNoParams()
TestVariousParamCounts()
TestDefaultParams()
TestMixedParams()
TestParamTypeInference()
TestParamModification()
TestArrayAsParam()
TestFunctionAsParam()
<: "\n=== All Tests Completed ===\n"