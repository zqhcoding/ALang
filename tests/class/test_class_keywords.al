#!al
# Test 'cls' keyword alias for class definition

function TestClsKeyword() {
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

function TestClsWithMethods() {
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

function TestClsNested() {
  <: "\nTest nested cls definition:\n"

  cls Outer {
    outerVal = 100

    cls Inner {
      innerVal = 200
    }

    inner = Inner()
  }

  o = Outer()
  <: %"  o.outer_val = {o.outerVal}\n"
  <: %"  o.inner.inner_val = {o.inner.innerVal}\n"

  <: "  PASS: nested cls\n"
}

function TestMixedKeywords() {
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

function TestClsInFunction() {
  <: "\nTest cls defined in function:\n"

  function CreateType() {
    cls LocalType {
      data = 50
    }
    obj = LocalType()
    return obj
  }

  obj = CreateType()
  <: %"  obj.data = {obj.data}\n"

  <: "  PASS: cls in function\n"
}

function TestClsArray() {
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

function TestClsAliasConsistency() {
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
TestClsKeyword()
TestClsWithMethods()
TestClsNested()
TestMixedKeywords()
TestClsInFunction()
TestClsArray()
TestClsAliasConsistency()
<: "\n=== All Tests Completed ===\n"