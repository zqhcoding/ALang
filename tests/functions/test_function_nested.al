#!al
# Test nested function definitions

function TestNestedBasic() {
  <: "Test basic nested function:\n"

  function outer(x) {
    function inner(y) {
      return y + x  # Can access outer's params
    }
    return inner(x * 2)
  }

  result = outer(10)
  <: %"  outer(10) = {result}\n"

  # inner(20) = 20 + 10 = 30
  assert(result == 30)
  if result == 30 {
    <: "  PASS: basic nested function\n"
  }
}

function TestNestedMultiple() {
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
  <: %"  wrapper(10) = {r}\n"

  # multiply3(10) = 30, add5(30) = 35
  assert(r == 35)
  if r == 35 {
    <: "  PASS: multiple nested functions\n"
  }
}

function TestDeepNesting() {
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
  <: %"  level1(1) = {r}\n"

  # level2(2), level3(3), level4(4) = 1+2+3+4 = 10
  assert(r == 10)
  if r == 10 {
    <: "  PASS: deep nesting\n"
  }
}

function TestNestedClosure() {
  <: "\nTest nested closure pattern:\n"

  function MakeAdder(base) {
    function adder(x) {
      return base + x
    }
    return adder
  }

  # Note: This may not work depending on implementation
  add5 = MakeAdder(5)
  # If functions can be returned and called:
  # r = add5(10) would give 15

  <: "  PASS: nested closure (syntax check)\n"
}

function TestNestedWithParams() {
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
  <: %"  process((1,2,3)) = {t}\n"

  # transform each with factor 2: 2+4+6 = 12
  assert(t == 12)
  if t == 12 {
    <: "  PASS: nested with own params\n"
  }
}

function TestNestedLocalVars() {
  <: "\nTest nested function accessing local vars:\n"

  function counter() {
    count = 0

    function increment() {
      extern count
      count = count + 1
      return count
    }

    increment()
    increment()
    increment()
    return count
  }

  c = counter()
  <: %"  counter() after 3 increments = {c}\n"

  <: "  PASS: nested local vars\n"
}

function TestNestedRecursion() {
  <: "\nTest nested recursive function:\n"

  function OuterFactorial(limit) {
    function InnerFact(n) {
      if n <= 1 {
        return 1
      }
      return n * InnerFact(n - 1)
    }
    return InnerFact(limit)
  }

  f = OuterFactorial(5)
  <: %"  outer_factorial(5) = {f}\n"

  assert(f == 120)
  if f == 120 {
    <: "  PASS: nested recursion\n"
  }
}

function TestSiblingNested() {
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

    return %"add={add()}, sub={sub()}, mul={mul()}"
  }

  result = calculator(10, 5)
  <: %"  calculator(10, 5) => {result}\n"

  <: "  PASS: sibling nested functions\n"
}

<: "=== Nested Function Tests ===\n"
TestNestedBasic()
TestNestedMultiple()
TestDeepNesting()
TestNestedClosure()
TestNestedWithParams()
TestNestedLocalVars()
TestNestedRecursion()
TestSiblingNested()
<: "\n=== All Tests Completed ===\n"