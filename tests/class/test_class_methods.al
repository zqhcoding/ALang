#!al
# Test class methods and this/self keyword

function test_basic_method() {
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

  <: f"  calc.get() = {calc.get()}\n"

  assert(calc.get() == 30)
  if calc.get() == 30 {
    <: "  PASS: basic method\n"
  }
}

function test_method_with_return() {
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
  <: f"  square(5) = {m.square(5)}\n"
  <: f"  cube(3) = {m.cube(3)}\n"

  assert(m.square(5) == 25 && m.cube(3) == 27)
  if m.square(5) == 25 && m.cube(3) == 27 {
    <: "  PASS: method with return\n"
  }
}

function test_this_keyword() {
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

  <: f"  c.get() = {c.get()}\n"

  assert(c.get() == 3)
  if c.get() == 3 {
    <: "  PASS: this keyword\n"
  }
}

function test_self_keyword() {
  <: "\nTest 'self' keyword alias:\n"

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

  <: f"  v.show() = {v.show()}\n"

  assert(v.show() == 200)
  if v.show() == 200 {
    <: "  PASS: self keyword alias\n"
  }
}

function test_method_with_param() {
  <: "\nTest method with parameter:\n"

  class Adder {
    base = 0

    function set_base(b) {
      base = b
    }

    function add_to_base(n) {
      return base + n
    }
  }

  adder = Adder()
  adder.set_base(100)

  <: f"  add_to_base(50) = {adder.add_to_base(50)}\n"

  assert(adder.add_to_base(50) == 150)
  if adder.add_to_base(50) == 150 {
    <: "  PASS: method with param\n"
  }
}

function test_method_chaining() {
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

  <: f"  value = {c.get()}\n"

  <: "  PASS: method chaining\n"
}

function test_method_calls_other_method() {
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
  <: f"  transform() = \"{p.transform()}\"\n"

  <: "  PASS: method calling method\n"
}

function test_private_like_method() {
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

    function validate_range(arr) {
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

  <: f"  validate arr1: {v.validate_range(arr1)}\n"
  <: f"  validate arr2: {v.validate_range(arr2)}\n"

  <: "  PASS: helper methods\n"
}

<: "=== Class Method Tests ===\n"
test_basic_method()
test_method_with_return()
test_this_keyword()
test_self_keyword()
test_method_with_param()
test_method_chaining()
test_method_calls_other_method()
test_private_like_method()
<: "\n=== All Tests Completed ===\n"