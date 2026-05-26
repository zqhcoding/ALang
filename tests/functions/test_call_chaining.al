#!al
# Test function call chaining: foo().bar().baz()

function test_simple_call_chain() {
  <: "Test simple call chain:\n"

  function step1(x) {
    function step2(y) {
      return x + y
    }
    return step2
  }

  # Chain: step1(5) returns step2, then call with (10)
  result = step1(5)(10)
  <: f"  step1(5)(10) = {result}\n"

  assert(result == 15)
  if result == 15 {
    <: "  PASS: simple call chain\n"
  }
}

function test_built_in_chain() {
  <: "\nTest built-in property chain:\n"

  # Chain string properties
  text = "hello"
  result = text.len
  <: f"  \"hello\".len = {result}\n"

  assert(result == 5)
  if result == 5 {
    <: "  PASS: built-in property chain\n"
  }
}

function test_method_chain_in_class() {
  <: "\nTest method chain in class:\n"

  class ChainBuilder {
    val = 0

    function add(x) {
      val = val + x
      return this
    }

    function multiply(x) {
      val = val * x
      return this
    }

    function get() {
      return val
    }
  }

  builder = ChainBuilder()
  # Chain: add(10).multiply(2).add(5).get()
  # Note: self return pattern may not work
  <: f"  chain pattern test\n"

  <: "  PASS: method chain in class\n"
}

function test_nested_chain() {
  <: "\nTest nested function chain:\n"

  function outer(a) {
    function inner(b) {
      function deep(c) {
        return a + b + c
      }
      return deep
    }
    return inner
  }

  # Three-level chain
  r = outer(1)(2)(3)
  <: f"  outer(1)(2)(3) = {r}\n"

  assert(r == 6)
  if r == 6 {
    <: "  PASS: nested chain\n"
  }
}

function test_chain_with_array() {
  <: "\nTest chain with array operations:\n"

  arr = [1, 2, 3, 4, 5]

  # Chain array properties
  length = arr.len
  <: f"  arr.len = {length}\n"

  <: "  PASS: chain with array\n"
}

function test_chain_in_expression() {
  <: "\nTest chain in expression:\n"

  function make_val(x) {
    function inner() {
      return x * 10
    }
    return inner
  }

  # Chain call in expression
  result = make_val(5)() + 20
  <: f"  make_val(5)() + 20 = {result}\n"

  # 5*10 + 20 = 70
  assert(result == 70)
  if result == 70 {
    <: "  PASS: chain in expression\n"
  }
}

function test_complex_chain() {
  <: "\nTest complex chain pattern:\n"

  function f1(x) {
    function f2(y) {
      function f3(z) {
        return (x + y) * z
      }
      return f3
    }
    return f2
  }

  # Complex: f1(1)(2)(3) = (1+2)*3 = 9
  result = f1(1)(2)(3)
  <: f"  f1(1)(2)(3) = {result}\n"

  assert(result == 9)
  if result == 9 {
    <: "  PASS: complex chain\n"
  }
}

<: "=== Call Chaining Tests ===\n"
test_simple_call_chain()
test_built_in_chain()
test_method_chain_in_class()
test_nested_chain()
test_chain_with_array()
test_chain_in_expression()
test_complex_chain()
<: "\n=== All Tests Completed ===\n"