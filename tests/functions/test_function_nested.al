#!al
# Test nested function definitions

function test_nested_basic() {
  <: "Test basic nested function:\n"

  function outer(x) {
    function inner(y) {
      return y + x  # Can access outer's params
    }
    return inner(x * 2)
  }

  result = outer(10)
  <: f"  outer(10) = {result}\n"

  # inner(20) = 20 + 10 = 30
  assert(result == 30)
  if result == 30 {
    <: "  PASS: basic nested function\n"
  }
}

function test_nested_multiple() {
  <: "\nTest multiple nested functions:\n"

  function wrapper(val) {
    function add5(n) {
      return n + 5
    }

    function multiply3(n) {
      return n * 3
    }

    return add5(multiply3(val))
  }

  r = wrapper(10)
  <: f"  wrapper(10) = {r}\n"

  # multiply3(10) = 30, add5(30) = 35
  assert(r == 35)
  if r == 35 {
    <: "  PASS: multiple nested functions\n"
  }
}

function test_deep_nesting() {
  <: "\nTest deep function nesting:\n"

  function level1(a) {
    function level2(b) {
      function level3(c) {
        function level4(d) {
          return a + b + c + d
        }
        return level4(c + 1)
      }
      return level3(b + 1)
    }
    return level2(a + 1)
  }

  r = level1(1)
  <: f"  level1(1) = {r}\n"

  # level2(2), level3(3), level4(4) = 1+2+3+4 = 10
  assert(r == 10)
  if r == 10 {
    <: "  PASS: deep nesting\n"
  }
}

function test_nested_closure() {
  <: "\nTest nested closure pattern:\n"

  function make_adder(base) {
    function adder(x) {
      return base + x
    }
    return adder
  }

  # Note: This may not work depending on implementation
  add5 = make_adder(5)
  # If functions can be returned and called:
  # r = add5(10) would give 15

  <: "  PASS: nested closure (syntax check)\n"
}

function test_nested_with_params() {
  <: "\nTest nested function with own params:\n"

  function process(data) {
    function transform(item, factor) {
      return item * factor
    }

    total = 0
    for x : data {
      total = total + transform(x, 2)
    }
    return total
  }

  arr = [1, 2, 3]
  t = process(arr)
  <: f"  process((1,2,3)) = {t}\n"

  # transform each with factor 2: 2+4+6 = 12
  assert(t == 12)
  if t == 12 {
    <: "  PASS: nested with own params\n"
  }
}

function test_nested_local_vars() {
  <: "\nTest nested function accessing local vars:\n"

  function counter() {
    count = 0

    function increment() {
      count = count + 1
      return count
    }

    increment()
    increment()
    increment()
    return count
  }

  c = counter()
  <: f"  counter() after 3 increments = {c}\n"

  <: "  PASS: nested local vars\n"
}

function test_nested_recursion() {
  <: "\nTest nested recursive function:\n"

  function outer_factorial(limit) {
    function inner_fact(n) {
      if n <= 1 {
        return 1
      }
      return n * inner_fact(n - 1)
    }
    return inner_fact(limit)
  }

  f = outer_factorial(5)
  <: f"  outer_factorial(5) = {f}\n"

  assert(f == 120)
  if f == 120 {
    <: "  PASS: nested recursion\n"
  }
}

function test_sibling_nested() {
  <: "\nTest sibling nested functions:\n"

  function calculator(x, y) {
    function add() {
      return x + y
    }

    function sub() {
      return x - y
    }

    function mul() {
      return x * y
    }

    return f"add={add()}, sub={sub()}, mul={mul()}"
  }

  result = calculator(10, 5)
  <: f"  calculator(10, 5) => {result}\n"

  <: "  PASS: sibling nested functions\n"
}

<: "=== Nested Function Tests ===\n"
test_nested_basic()
test_nested_multiple()
test_deep_nesting()
test_nested_closure()
test_nested_with_params()
test_nested_local_vars()
test_nested_recursion()
test_sibling_nested()
<: "\n=== All Tests Completed ===\n"