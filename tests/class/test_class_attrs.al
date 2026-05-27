#!al
# Test class attributes: read, set, dynamic

function test_attribute_read() {
  <: "Test attribute read:\n"

  class Data {
    value = 100
    name = "test"
    flag = true
  }

  d = Data()

  <: %"  d.value = {d.value}\n"
  <: %"  d.name = \"{d.name}\"\n"
  <: %"  d.flag = {d.flag}\n"

  <: "  PASS: attribute read\n"
}

function test_attribute_write() {
  <: "\nTest attribute write:\n"

  class Config {
    setting1 = 0
    setting2 = ""
  }

  cfg = Config()
  cfg.setting1 = 42
  cfg.setting2 = "configured"

  <: %"  setting1 = {cfg.setting1}\n"
  <: %"  setting2 = \"{cfg.setting2}\"\n"

  assert(cfg.setting1 == 42)
  if cfg.setting1 == 42 {
    <: "  PASS: attribute write\n"
  }
}

function test_attribute_from_expression() {
  <: "\nTest attribute from expression:\n"

  class Calc {
    result = 0
  }

  c = Calc()
  x = 10
  y = 20

  c.result = x + y
  <: %"  c.result = {c.result}\n"

  assert(c.result == 30)
  if c.result == 30 {
    <: "  PASS: attribute from expression\n"
  }
}

function test_nested_attribute() {
  <: "\nTest nested attribute access:\n"

  class Inner {
    val = 0
  }

  class Outer {
    inner = Inner()
    count = 0
  }

  o = Outer()
  o.inner.val = 500

  <: %"  o.inner.val = {o.inner.val}\n"

  assert(o.inner.val == 500)
  if o.inner.val == 500 {
    <: "  PASS: nested attribute\n"
  }
}

function test_attribute_in_expression() {
  <: "\nTest attribute in expression:\n"

  class Point {
    x = 10
    y = 20
  }

  p = Point()
  sum = p.x + p.y
  diff = p.x - p.y

  <: %"  x + y = {sum}\n"
  <: %"  x - y = {diff}\n"

  assert(sum == 30 && diff == -10)
  if sum == 30 && diff == -10 {
    <: "  PASS: attribute in expression\n"
  }
}

function test_attribute_in_condition() {
  <: "\nTest attribute in condition:\n"

  class Threshold {
    value = 50
  }

  t = Threshold()

  if t.value > 40 {
    <: "  value > 40\n"
  }

  if t.value < 100 {
    <: "  value < 100\n"
  }

  <: "  PASS: attribute in condition\n"
}

function test_attribute_iteration() {
  <: "\nTest attribute iteration:\n"

  class Items {
    data = [1, 2, 3]
  }

  items = Items()
  total = 0

  for x : items.data {
    total = total + x
  }
  <: %"  sum of data = {total}\n"

  assert(total == 6)
  if total == 6 {
    <: "  PASS: attribute iteration\n"
  }
}

function test_dynamic_attribute() {
  <: "\nTest dynamic attribute addition:\n"

  class Dynamic {
    base = 10
  }

  d = Dynamic()

  # Add new attribute dynamically
  d.extra = 20

  <: %"  d.base = {d.base}\n"
  <: %"  d.extra = {d.extra}\n"

  <: "  PASS: dynamic attribute\n"
}

function test_attribute_chain() {
  <: "\nTest attribute chain:\n"

  class A {
    val = 100
  }

  class B {
    a = A()
  }

  class C {
    b = B()
  }

  c = C()
  <: %"  c.b.a.val = {c.b.a.val}\n"

  assert(c.b.a.val == 100)
  if c.b.a.val == 100 {
    <: "  PASS: attribute chain\n"
  }
}

<: "=== Class Attribute Tests ===\n"
test_attribute_read()
test_attribute_write()
test_attribute_from_expression()
test_nested_attribute()
test_attribute_in_expression()
test_attribute_in_condition()
test_attribute_iteration()
test_dynamic_attribute()
test_attribute_chain()
<: "\n=== All Tests Completed ===\n"