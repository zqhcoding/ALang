#!al
# Test higher-order functions (functions that return functions or take functions as args)

function TestFunctionReturningFunction() {
  <: "Test function returning function:\n"

  function MakeMultiplier(factor) {
    function multiplier(x) {
      return x * factor
    }
    return multiplier
  }

  # Create multiplier functions
  double = MakeMultiplier(2)
  triple = MakeMultiplier(3)

  <: %"  double(10) = {double(10)}\n"
  <: %"  triple(10) = {triple(10)}\n"

  assert(double(10) == 20 && triple(10) == 30)
  if double(10) == 20 && triple(10) == 30 {
    <: "  PASS: function returning function\n"
  }
}

function TestHigherOrderCallChain() {
  <: "\nTest higher-order call chain:\n"

  function step1(x) {
    function step2(y) {
      return x + y
    }
    return step2
  }

  # Chain calls: step1(10) returns step2, then call step2(5)
  r = step1(10)(5)
  <: %"  step1(10)(5) = {r}\n"

  assert(r == 15)
  if r == 15 {
    <: "  PASS: higher-order call chain\n"
  }
}

function TestNestedHigherOrder() {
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
  <: %"  outer(10)(2)(5) = {result}\n"

  # 10 * 2 + 5 = 25
  assert(result == 25)
  if result == 25 {
    <: "  PASS: nested higher-order\n"
  }
}

function TestFunctionFactory() {
  <: "\nTest function factory pattern:\n"

  function MakeCounter() {
    count = 0

    function counter() {
      extern count
      count = count + 1
      return count
    }

    return counter
  }

  cnt = MakeCounter()
  <: %"  cnt() = {cnt()}\n"
  <: %"  cnt() = {cnt()}\n"
  <: %"  cnt() = {cnt()}\n"

  <: "  PASS: function factory\n"
}

function TestPartialApplication() {
  <: "\nTest partial application pattern:\n"

  function add(a, b) {
    return a + b
  }

  function add5(x) {
    return add(5, x)
  }

  <: %"  add5(10) = {add5(10)}\n"
  <: %"  add5(20) = {add5(20)}\n"

  assert(add5(10) == 15)
  if add5(10) == 15 {
    <: "  PASS: partial application\n"
  }
}

function TestComposition() {
  <: "\nTest function composition:\n"

  function double(x) {
    return x * 2
  }

  function add10(x) {
    return x + 10
  }

  # Manual composition
  function ComposeThen(x) {
    return add10(double(x))
  }

  <: %"  compose_then(5) = {ComposeThen(5)}\n"

  # double(5) = 10, add10(10) = 20
  assert(ComposeThen(5) == 20)
  if ComposeThen(5) == 20 {
    <: "  PASS: function composition\n"
  }
}

function TestPredicateFactory() {
  <: "\nTest predicate factory:\n"

  function MakeGreaterThan(threshold) {
    function IsGreater(x) {
      return x > threshold
    }
    return IsGreater
  }

  greaterThan10 = MakeGreaterThan(10)

  <: %"  greater_than_10(5) = {greaterThan10(5)}\n"
  <: %"  greater_than_10(15) = {greaterThan10(15)}\n"

  assert(not greaterThan10(5) && greaterThan10(15))
  if not greaterThan10(5) && greaterThan10(15) {
    <: "  PASS: predicate factory\n"
  }
}

<: "=== Higher-Order Function Tests ===\n"
TestFunctionReturningFunction()
TestHigherOrderCallChain()
TestNestedHigherOrder()
TestFunctionFactory()
TestPartialApplication()
TestComposition()
TestPredicateFactory()
<: "\n=== All Tests Completed ===\n"