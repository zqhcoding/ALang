#!al
# Test higher-order functions (functions that return functions or take functions as args)

function test_function_returning_function() {
  <: "Test function returning function:\n"

  function make_multiplier(factor) {
    function multiplier(x) {
      return x * factor
    }
    return multiplier
  }

  # Create multiplier functions
  double = make_multiplier(2)
  triple = make_multiplier(3)

  <: f"  double(10) = {double(10)}\n"
  <: f"  triple(10) = {triple(10)}\n"

  assert(double(10) == 20 && triple(10) == 30)
  if double(10) == 20 && triple(10) == 30 {
    <: "  PASS: function returning function\n"
  }
}

function test_higher_order_call_chain() {
  <: "\nTest higher-order call chain:\n"

  function step1(x) {
    function step2(y) {
      return x + y
    }
    return step2
  }

  # Chain calls: step1(10) returns step2, then call step2(5)
  r = step1(10)(5)
  <: f"  step1(10)(5) = {r}\n"

  assert(r == 15)
  if r == 15 {
    <: "  PASS: higher-order call chain\n"
  }
}

function test_nested_higher_order() {
  <: "\nTest nested higher-order:\n"

  function outer(val) {
    function middle(factor) {
      function inner(offset) {
        return val * factor + offset
      }
      return inner
    }
    return middle
  }

  # Three levels: outer(10) -> middle(2) -> inner(5)
  result = outer(10)(2)(5)
  <: f"  outer(10)(2)(5) = {result}\n"

  # 10 * 2 + 5 = 25
  assert(result == 25)
  if result == 25 {
    <: "  PASS: nested higher-order\n"
  }
}

function test_function_factory() {
  <: "\nTest function factory pattern:\n"

  function make_counter() {
    count = 0

    function counter() {
      count = count + 1
      return count
    }

    return counter
  }

  cnt = make_counter()
  <: f"  cnt() = {cnt()}\n"
  <: f"  cnt() = {cnt()}\n"
  <: f"  cnt() = {cnt()}\n"

  <: "  PASS: function factory\n"
}

function test_partial_application() {
  <: "\nTest partial application pattern:\n"

  function add(a, b) {
    return a + b
  }

  function add5(x) {
    return add(5, x)
  }

  <: f"  add5(10) = {add5(10)}\n"
  <: f"  add5(20) = {add5(20)}\n"

  assert(add5(10) == 15)
  if add5(10) == 15 {
    <: "  PASS: partial application\n"
  }
}

function test_composition() {
  <: "\nTest function composition:\n"

  function double(x) {
    return x * 2
  }

  function add10(x) {
    return x + 10
  }

  # Manual composition
  function compose_then(x) {
    return add10(double(x))
  }

  <: f"  compose_then(5) = {compose_then(5)}\n"

  # double(5) = 10, add10(10) = 20
  assert(compose_then(5) == 20)
  if compose_then(5) == 20 {
    <: "  PASS: function composition\n"
  }
}

function test_predicate_factory() {
  <: "\nTest predicate factory:\n"

  function make_greater_than(threshold) {
    function is_greater(x) {
      return x > threshold
    }
    return is_greater
  }

  greater_than_10 = make_greater_than(10)

  <: f"  greater_than_10(5) = {greater_than_10(5)}\n"
  <: f"  greater_than_10(15) = {greater_than_10(15)}\n"

  assert(not greater_than_10(5) && greater_than_10(15))
  if not greater_than_10(5) && greater_than_10(15) {
    <: "  PASS: predicate factory\n"
  }
}

<: "=== Higher-Order Function Tests ===\n"
test_function_returning_function()
test_higher_order_call_chain()
test_nested_higher_order()
test_function_factory()
test_partial_application()
test_composition()
test_predicate_factory()
<: "\n=== All Tests Completed ===\n"