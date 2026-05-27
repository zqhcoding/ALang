#!al
# Test function keyword aliases: func, def, method

function test_func_keyword() {
  <: "Test 'func' keyword alias:\n"

  # Using 'func' instead of 'function'
  func add(a, b) {
    return a + b
  }

  result = add(5, 10)
  <: %"  func add(5, 10) = {result}\n"

  assert(result == 15)
  if result == 15 {
    <: "  PASS: 'func' keyword works\n"
  }
}

function test_def_keyword() {
  <: "\nTest 'de%' keyword alias:\n"

  # Using 'de%' instead of 'function'
  def multiply(a, b) {
    return a * b
  }

  result = multiply(4, 5)
  <: %"  def multiply(4, 5) = {result}\n"

  assert(result == 20)
  if result == 20 {
    <: "  PASS: 'de%' keyword works\n"
  }
}

function test_method_keyword() {
  <: "\nTest 'method' keyword alias:\n"

  # Using 'method' instead of 'function'
  method subtract(a, b) {
    return a - b
  }

  result = subtract(10, 3)
  <: %"  method subtract(10, 3) = {result}\n"

  assert(result == 7)
  if result == 7 {
    <: "  PASS: 'method' keyword works\n"
  }
}

function test_mixed_keywords() {
  <: "\nTest mixed keyword usage:\n"

  # Different keywords for different functions
  function square(x) {
    return x * x
  }

  func cube(x) {
    return x * x * x
  }

  def power4(x) {
    return x * x * x * x
  }

  <: %"  function square(2) = {square(2)}\n"
  <: %"  func cube(2) = {cube(2)}\n"
  <: %"  def power4(2) = {power4(2)}\n"

  assert(square(2) == 4 && cube(2) == 8 && power4(2) == 16)
  if square(2) == 4 && cube(2) == 8 && power4(2) == 16 {
    <: "  PASS: mixed keywords work\n"
  }
}

function test_aliases_in_class() {
  <: "\nTest aliases in class methods:\n"

  class Calculator {
    func add(a, b) {
      return a + b
    }

    def multiply(a, b) {
      return a * b
    }

    method subtract(a, b) {
      return a - b
    }
  }

  calc = Calculator()

  <: %"  calc.add(5, 3) = {calc.add(5, 3)}\n"
  <: %"  calc.multiply(5, 3) = {calc.multiply(5, 3)}\n"
  <: %"  calc.subtract(5, 3) = {calc.subtract(5, 3)}\n"

  assert(calc.add(5, 3) == 8 && calc.multiply(5, 3) == 15 && calc.subtract(5, 3) == 2)
  if calc.add(5, 3) == 8 && calc.multiply(5, 3) == 15 && calc.subtract(5, 3) == 2 {
    <: "  PASS: aliases in class\n"
  }
}

function test_nested_aliases() {
  <: "\nTest nested function with aliases:\n"

  function outer(x) {
    func inner(y) {
      return x + y
    }
    return inner(10)
  }

  result = outer(5)
  <: %"  outer(5) with nested func = {result}\n"

  assert(result == 15)
  if result == 15 {
    <: "  PASS: nested aliases\n"
  }
}

<: "=== Function Keyword Alias Tests ===\n"
test_func_keyword()
test_def_keyword()
test_method_keyword()
test_mixed_keywords()
test_aliases_in_class()
test_nested_aliases()
<: "\n=== All Tests Completed ===\n"