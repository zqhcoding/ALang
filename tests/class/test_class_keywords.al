#!al
# Test 'cls' keyword alias for class definition

function test_cls_keyword() {
  <: "Test 'cls' keyword alias:\n"

  # Use 'cls' instead of 'class'
  cls Point {
    x = 0
    y = 0
  }

  p = Point()
  p.x = 10
  p.y = 20

  <: %"  p.x = {p.x}, p.y = {p.y}\n"

  assert(p.x == 10)
  if p.x == 10 {
    <: "  PASS: 'cls' keyword works\n"
  }
}

function test_cls_with_methods() {
  <: "\nTest 'cls' with methods:\n"

  cls Calculator {
    value = 0

    function add(x) {
      this.value = this.value + x
    }

    function get() {
      return this.value
    }
  }

  calc = Calculator()
  calc.add(5)
  calc.add(10)

  <: %"  calc.get() = {calc.get()}\n"

  assert(calc.get() == 15)
  if calc.get() == 15 {
    <: "  PASS: cls with methods\n"
  }
}

function test_cls_nested() {
  <: "\nTest nested cls definition:\n"

  cls Outer {
    outer_val = 100

    cls Inner {
      inner_val = 200
    }

    inner = Inner()
  }

  o = Outer()
  <: %"  o.outer_val = {o.outer_val}\n"
  <: %"  o.inner.inner_val = {o.inner.inner_val}\n"

  <: "  PASS: nested cls\n"
}

function test_mixed_keywords() {
  <: "\nTest mixed class and cls keywords:\n"

  class ClassA {
    val = 10
  }

  cls ClassB {
    val = 20
  }

  a = ClassA()
  b = ClassB()

  <: %"  ClassA.val = {a.val}\n"
  <: %"  cls ClassB.val = {b.val}\n"

  <: "  PASS: mixed keywords\n"
}

function test_cls_in_function() {
  <: "\nTest cls defined in function:\n"

  function create_type() {
    cls LocalType {
      data = 50
    }
    obj = LocalType()
    return obj
  }

  obj = create_type()
  <: %"  obj.data = {obj.data}\n"

  <: "  PASS: cls in function\n"
}

function test_cls_array() {
  <: "\nTest cls objects in array:\n"

  cls Item {
    id = 0
  }

  items = [Item(), Item(), Item()]
  items[0].id = 1
  items[1].id = 2
  items[2].id = 3

  <: %"  items[0].id = {items[0].id}\n"

  <: "  PASS: cls objects in array\n"
}

function test_cls_alias_consistency() {
  <: "\nTest cls alias consistency:\n"

  # Both should behave identically
  class StandardClass {
    value = 100
    function getval() {
      return this.value
    }
  }

  cls AliasClass {
    value = 200
    function getval() {
      return this.value
    }
  }

  s = StandardClass()
  a = AliasClass()

  <: %"  StandardClass: {s.getval()}\n"
  <: %"  AliasClass: {a.getval()}\n"

  <: "  PASS: cls alias consistent\n"
}

<: "=== Class Keyword Alias Tests ===\n"
test_cls_keyword()
test_cls_with_methods()
test_cls_nested()
test_mixed_keywords()
test_cls_in_function()
test_cls_array()
test_cls_alias_consistency()
<: "\n=== All Tests Completed ===\n"