#!al
# Test function return values

function TestSingleReturn() {
  <: "Test single return statement:\n"

  function GetValue() {
    return 42
  }

  v = GetValue()
  <: %"  get_value() = {v}\n"

  assert(v == 42)
  if v == 42 {
    <: "  PASS: single return\n"
  }
}

function TestEarlyReturn() {
  <: "\nTest early return:\n"

  function CheckPositive(n) {
    if n < 0 {
      return false
    }
    return true
  }

  <: %"  check_positive(5) = {CheckPositive(5)}\n"
  <: %"  check_positive(-3) = {CheckPositive(-3)}\n"

  assert(CheckPositive(5) && not CheckPositive(-3))
  if CheckPositive(5) && not CheckPositive(-3) {
    <: "  PASS: early return\n"
  }
}

function TestMultipleReturnPaths() {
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

  <: %"  classify(-5) = \"{classify(-5)}\"\n"
  <: %"  classify(0) = \"{classify(0)}\"\n"
  <: %"  classify(5) = \"{classify(5)}\"\n"
  <: %"  classify(100) = \"{classify(100)}\"\n"

  assert(classify(-5) == "negative" && classify(0) == "zero" && classify(5) == "small" && classify(100) == "large")
  if classify(-5) == "negative" && classify(0) == "zero" && classify(5) == "small" && classify(100) == "large" {
    <: "  PASS: multiple return paths\n"
  }
}

function TestReturnExpression() {
  <: "\nTest return with complex expression:\n"

  function compute(a, b, c) {
    return (a + b) * c - a / b
  }

  result = compute(10, 5, 3)
  <: %"  compute(10, 5, 3) = {result}\n"

  # (10+5)*3 - 10/5 = 45 - 2 = 43
  assert(result == 43)
  if result == 43 {
    <: "  PASS: return expression\n"
  }
}

function TestReturnInLoop() {
  <: "\nTest return inside loop:\n"

  function FindFirst(arr, target) {
    for x : arr {
      if x == target {
        return x
      }
    }
    return -1  # Not found
  }

  arr = [10, 20, 30, 40, 50]

  <: %"  find_first(arr, 30) = {FindFirst(arr, 30)}\n"
  <: %"  find_first(arr, 25) = {FindFirst(arr, 25)}\n"

  assert(FindFirst(arr, 30) == 30 && FindFirst(arr, 25) == -1)
  if FindFirst(arr, 30) == 30 && FindFirst(arr, 25) == -1 {
    <: "  PASS: return in loop\n"
  }
}

function TestNoReturnValue() {
  <: "\nTest function without return value:\n"

  function DoSomething(x) {
    <: %"    processing {x}\n"
    # No return statement
  }

  DoSomething(100)

  <: "  PASS: function without return\n"
}

function TestReturnVoidExplicit() {
  <: "\nTest explicit void return:\n"

  function VoidFunc(x) {
    <: %"    value: {x}\n"
    return  # Explicit void return
  }

  VoidFunc(50)

  <: "  PASS: explicit void return\n"
}

function TestReturnDifferentTypes() {
  <: "\nTest returning different types:\n"

  function ReturnInt() {
    return 100
  }

  function ReturnFloat() {
    return 3.14159
  }

  function ReturnStr() {
    return "hello"
  }

  function ReturnBool() {
    return true
  }

  <: %"  int: {ReturnInt()}\n"
  <: %"  float: {ReturnFloat()}\n"
  <: %"  str: {ReturnStr()}\n"
  <: %"  bool: {ReturnBool()}\n"

  <: "  PASS: return different types\n"
}

function TestNestedReturn() {
  <: "\nTest nested function return:\n"

  function outer(x) {
    function inner(y) {
      return y * 2
    }
    return inner(x) + 10
  }

  r = outer(5)
  <: %"  outer(5) = {r}\n"

  # inner(5)*2 = 10, +10 = 20
  assert(r == 20)
  if r == 20 {
    <: "  PASS: nested return\n"
  }
}

<: "=== Function Return Tests ===\n"
TestSingleReturn()
TestEarlyReturn()
TestMultipleReturnPaths()
TestReturnExpression()
TestReturnInLoop()
TestNoReturnValue()
TestReturnVoidExplicit()
TestReturnDifferentTypes()
TestNestedReturn()
<: "\n=== All Tests Completed ===\n"