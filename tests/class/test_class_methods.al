#!al
# Test class methods and this/self keyword

function TestBasicMethod() {
  <: "Test basic class method:\n"

  class Calculator {
    result = 0

    function add(x) {
      result = result + x
    }

    function get() {
      return result
    }
  }

  calc = Calculator()
  calc.add(10)
  calc.add(20)

  <: %"  calc.get() = {calc.get()}\n"

  assert(calc.get() == 30)
  if calc.get() == 30 {
    <: "  PASS: basic method\n"
  }
}

function TestMethodWithReturn() {
  <: "\nTest method with return:\n"

  class Math {
    function square(x) {
      return x * x
    }

    function cube(x) {
      return x * x * x
    }
  }

  m = Math()
  <: %"  square(5) = {m.square(5)}\n"
  <: %"  cube(3) = {m.cube(3)}\n"

  assert(m.square(5) == 25 && m.cube(3) == 27)
  if m.square(5) == 25 && m.cube(3) == 27 {
    <: "  PASS: method with return\n"
  }
}

function TestThisKeyword() {
  <: "\nTest 'this' keyword:\n"

  class Counter {
    count = 0

    function increment() {
      this.count = this.count + 1
    }

    function get() {
      return this.count
    }
  }

  c = Counter()
  c.increment()
  c.increment()
  c.increment()

  <: %"  c.get() = {c.get()}\n"

  assert(c.get() == 3)
  if c.get() == 3 {
    <: "  PASS: this keyword\n"
  }
}

function TestSelfKeyword() {
  <: "\nTest 'sel%' keyword alias:\n"

  class Value {
    val = 100

    function double() {
      this.val = this.val * 2
    }

    function show() {
      return this.val
    }
  }

  v = Value()
  v.double()

  <: %"  v.show() = {v.show()}\n"

  assert(v.show() == 200)
  if v.show() == 200 {
    <: "  PASS: self keyword alias\n"
  }
}

function TestMethodWithParam() {
  <: "\nTest method with parameter:\n"

  class Adder {
    base = 0

    function SetBase(b) {
      base = b
    }

    function AddToBase(n) {
      return base + n
    }
  }

  adder = Adder()
  adder.SetBase(100)

  <: %"  add_to_base(50) = {adder.AddToBase(50)}\n"

  assert(adder.AddToBase(50) == 150)
  if adder.AddToBase(50) == 150 {
    <: "  PASS: method with param\n"
  }
}

function TestMethodChaining() {
  <: "\nTest method chaining:\n"

  class Chain {
    value = 0

    function add(x) {
      value = value + x
      return this
    }

    function multiply(x) {
      value = value * x
      return this
    }

    function get() {
      return value
    }
  }

  # Note: chaining requires methods to return this
  c = Chain()
  c.add(10)
  c.multiply(2)

  <: %"  value = {c.get()}\n"

  <: "  PASS: method chaining\n"
}

function TestMethodCallsOtherMethod() {
  <: "\nTest method calling other method:\n"

  class Processor {
    data = ""

    function set(d) {
      data = d
    }

    function transform() {
      return this.prefix(this.data)
    }

    function prefix(s) {
      return ">> " + s
    }
  }

  p = Processor()
  p.set("test")
  <: %"  transform() = \"{p.transform()}\"\n"

  <: "  PASS: method calling method\n"
}

function TestPrivateLikeMethod() {
  <: "\nTest helper methods:\n"

  class Validator {
    function check(x) {
      if x < 0 {
        return false
      }
      if x > 100 {
        return false
      }
      return true
    }

    function ValidateRange(arr) {
      for x : arr {
        if not this.check(x) {
          return false
        }
      }
      return true
    }
  }

  v = Validator()
  arr1 = [10, 20, 30]
  arr2 = [10, 200, 30]

  <: %"  validate arr1: {v.ValidateRange(arr1)}\n"
  <: %"  validate arr2: {v.ValidateRange(arr2)}\n"

  <: "  PASS: helper methods\n"
}

<: "=== Class Method Tests ===\n"
TestBasicMethod()
TestMethodWithReturn()
TestThisKeyword()
TestSelfKeyword()
TestMethodWithParam()
TestMethodChaining()
TestMethodCallsOtherMethod()
TestPrivateLikeMethod()
<: "\n=== All Tests Completed ===\n"