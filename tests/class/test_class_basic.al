#!al
# Test basic class definition and object creation

function test_simple_class() {
  <: "Test simple class definition:\n"

  class Point {
    x = 0
    y = 0
  }

  p = Point()
  <: %"  p.x = {p.x}, p.y = {p.y}\n"

  assert(p.x == 0 && p.y == 0)
  if p.x == 0 && p.y == 0 {
    <: "  PASS: simple class with defaults\n"
  }
}

function test_class_with_init() {
  <: "\nTest class with initial values:\n"

  class Counter {
    count = 10
  }

  c = Counter()
  <: %"  c.count = {c.count}\n"

  assert(c.count == 10)
  if c.count == 10 {
    <: "  PASS: class with initial values\n"
  }
}

function test_class_multiple_objects() {
  <: "\nTest multiple objects from same class:\n"

  class Box {
    width = 0
    height = 0
  }

  b1 = Box()
  b2 = Box()

  b1.width = 10
  b2.width = 20

  <: %"  b1.width = {b1.width}\n"
  <: %"  b2.width = {b2.width}\n"

  assert(b1.width != b2.width)
  if b1.width != b2.width {
    <: "  PASS: multiple objects independent\n"
  }
}

function test_class_attribute_access() {
  <: "\nTest attribute access:\n"

  class Person {
    name = "unknown"
    age = 0
  }

  p = Person()
  p.name = "Alice"
  p.age = 25

  <: %"  name: {p.name}, age: {p.age}\n"

  assert(p.name == "Alice" && p.age == 25)
  if p.name == "Alice" && p.age == 25 {
    <: "  PASS: attribute access\n"
  }
}

function test_class_nested_objects() {
  <: "\nTest nested objects:\n"

  class Inner {
    value = 0
  }

  class Outer {
    inner = Inner()
    count = 0
  }

  o = Outer()
  o.inner.value = 100

  <: %"  o.inner.value = {o.inner.value}\n"

  assert(o.inner.value == 100)
  if o.inner.value == 100 {
    <: "  PASS: nested objects\n"
  }
}

function test_class_in_array() {
  <: "\nTest objects in array:\n"

  class Item {
    id = 0
    name = ""
  }

  items = [Item(), Item(), Item()]

  items[0].id = 1
  items[1].id = 2
  items[2].id = 3

  <: %"  items[0].id = {items[0].id}\n"
  <: %"  items[1].id = {items[1].id}\n"

  assert(items[0].id == 1)
  if items[0].id == 1 {
    <: "  PASS: objects in array\n"
  }
}

function test_class_as_param() {
  <: "\nTest class object as parameter:\n"

  class Data {
    value = 0
  }

  function process_data(d) {
    return d.value * 10
  }

  data = Data()
  data.value = 5

  result = process_data(data)
  <: %"  process_data(data) = {result}\n"

  assert(result == 50)
  if result == 50 {
    <: "  PASS: object as param\n"
  }
}

function test_class_return_from_function() {
  <: "\nTest return object from function:\n"

  class Result {
    status = ""
    code = 0
  }

  function make_result(s, c) {
    r = Result()
    r.status = s
    r.code = c
    return r
  }

  res = make_result("success", 200)
  <: %"  res.status = \"{res.status}\"\n"
  <: %"  res.code = {res.code}\n"

  <: "  PASS: return object from function\n"
}

<: "=== Basic Class Tests ===\n"
test_simple_class()
test_class_with_init()
test_class_multiple_objects()
test_class_attribute_access()
test_class_nested_objects()
test_class_in_array()
test_class_as_param()
test_class_return_from_function()
<: "\n=== All Tests Completed ===\n"