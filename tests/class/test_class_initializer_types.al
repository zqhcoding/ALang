#!al
# Test class initializer with expression default values

function test_class_with_class_attr_default() {
  <: "Test class with class expression as default:\n"

  class Inner {
    inner_val = 20
  }

  class Outer {
    outer_val = 10
    inner = Inner()
  }

  o = Outer()
  <: f"  o.outer_val = {o.outer_val}\n"
  <: f"  o.inner.inner_val = {o.inner.inner_val}\n"

  assert(o.outer_val == 10 && o.inner.inner_val == 20)
  if o.outer_val == 10 && o.inner.inner_val == 20 {
    <: "  PASS: class with class attr default\n"
  }
}

function test_class_with_expr_default() {
  <: "\nTest class with expression default:\n"

  class Config {
    name = "config"
    value = 10 * 2 + 5
  }

  c = Config()
  <: f"  c.name = {c.name}\n"
  <: f"  c.value = {c.value}\n"

  assert(c.name == "config" && c.value == 25)
  if c.name == "config" && c.value == 25 {
    <: "  PASS: class with expr default\n"
  }
}

function test_class_with_array_default() {
  <: "\nTest class with array default:\n"

  class Collection {
    items = [1, 2, 3]
  }

  col = Collection()
  <: f"  col.items = {col.items}\n"
  <: f"  col.items[0] = {col.items[0]}\n"

  assert(col.items[0] == 1 && col.items[1] == 2 && col.items[2] == 3)
  if col.items[0] == 1 && col.items[1] == 2 && col.items[2] == 3 {
    <: "  PASS: class with array default\n"
  }
}

function test_class_with_string_default() {
  <: "\nTest class with string expression default:\n"

  class Message {
    prefix = "Hello, "
    suffix = " World!"
    full = "prefix + suffix"
  }

  m = Message()
  <: f"  m.prefix = {m.prefix}\n"
  <: f"  m.suffix = {m.suffix}\n"

  assert(m.prefix == "Hello, " && m.suffix == " World!")
  if m.prefix == "Hello, " && m.suffix == " World!" {
    <: "  PASS: class with string default\n"
  }
}

<: "=== Class Expression Default Tests ===\n"
test_class_with_class_attr_default()
test_class_with_expr_default()
test_class_with_array_default()
test_class_with_string_default()
<: "\n=== All Tests Completed ===\n"