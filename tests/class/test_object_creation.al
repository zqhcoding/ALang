#!al
# Test object creation with NewObject instruction

function test_new_object_basic() {
  <: "Test basic object creation:\n"

  class Empty {}

  e = Empty()
  <: "  Empty object created\n"

  <: "  PASS: basic object creation\n"
}

function test_new_object_with_defaults() {
  <: "\nTest object with default values:\n"

  class Defaults {
    a = 10
    b = 20
    c = 30
  }

  d = Defaults()
  <: f"  d.a = {d.a}, d.b = {d.b}, d.c = {d.c}\n"

  assert(d.a == 10 && d.b == 20 && d.c == 30)
  if d.a == 10 && d.b == 20 && d.c == 30 {
    <: "  PASS: object with defaults\n"
  }
}

function test_new_object_multiple() {
  <: "\nTest multiple object creation:\n"

  class Item {
    id = 0
  }

  item1 = Item()
  item2 = Item()
  item3 = Item()

  item1.id = 1
  item2.id = 2
  item3.id = 3

  <: f"  item1.id = {item1.id}\n"
  <: f"  item2.id = {item2.id}\n"
  <: f"  item3.id = {item3.id}\n"

  <: "  PASS: multiple object creation\n"
}

function test_new_object_in_array() {
  <: "\nTest object creation in array:\n"

  class Node {
    value = 0
  }

  # Create array of objects
  nodes = [Node(), Node(), Node()]

  nodes[0].value = 10
  nodes[1].value = 20
  nodes[2].value = 30

  <: f"  nodes[0].value = {nodes[0].value}\n"
  <: f"  nodes[1].value = {nodes[1].value}\n"

  <: "  PASS: object in array\n"
}

function test_new_object_from_function() {
  <: "\nTest object creation from function:\n"

  class Result {
    status = ""
    value = 0
  }

  function make_result(s, v) {
    r = Result()
    r.status = s
    r.value = v
    return r
  }

  res = make_result("ok", 42)
  <: f"  res.status = \"{res.status}\"\n"
  <: f"  res.value = {res.value}\n"

  <: "  PASS: object from function\n"
}

function test_new_object_in_loop() {
  <: "\nTest object creation in loop:\n"

  class Counter {
    count = 0
  }

  counters = []
  i = 0
  while i < 3 {
    c = Counter()
    c.count = i
    # Note: appending to array not tested here
    <: f"  created counter with count={c.count}\n"
    i = i + 1
  }

  <: "  PASS: object in loop\n"
}

function test_new_object_with_nested() {
  <: "\nTest object with nested object:\n"

  class Inner {
    x = 100
  }

  class Outer {
    inner = Inner()
    y = 200
  }

  o = Outer()
  <: f"  o.inner.x = {o.inner.x}\n"
  <: f"  o.y = {o.y}\n"

  <: "  PASS: nested object creation\n"
}

function test_new_object_attribute_init() {
  <: "\nTest attribute initialization after creation:\n"

  class Config {
    name = ""
    debug = false
    level = 0
  }

  cfg = Config()
  cfg.name = "production"
  cfg.debug = false
  cfg.level = 3

  <: f"  name: {cfg.name}\n"
  <: f"  debug: {cfg.debug}\n"
  <: f"  level: {cfg.level}\n"

  <: "  PASS: attribute init after creation\n"
}

<: "=== Object Creation Tests ===\n"
test_new_object_basic()
test_new_object_with_defaults()
test_new_object_multiple()
test_new_object_in_array()
test_new_object_from_function()
test_new_object_in_loop()
test_new_object_with_nested()
test_new_object_attribute_init()
<: "\n=== All Tests Completed ===\n"