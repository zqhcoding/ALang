#!al
# Test class initializer with expression default values

function TestClassWithClassAttrDefault() {
  <: "Test class with class expression as default:\n"

  class Inner {
    InnerVal = 20
  }

  class Outer {
    OuterVal = 10
    inner = Inner()
  }

  o = Outer()
  <: %"  o.outer_val = {o.OuterVal}\n"
  <: %"  o.inner.inner_val = {o.inner.InnerVal}\n"

  assert(o.OuterVal == 10 && o.inner.InnerVal == 20)
  if o.OuterVal == 10 && o.inner.InnerVal == 20 {
    <: "  PASS: class with class attr default\n"
  }
}

function TestClassWithExprDefault() {
  <: "\nTest class with expression default:\n"

  class Config {
    name = "config"
    value = 10 * 2 + 5
  }

  c = Config()
  <: %"  c.name = {c.name}\n"
  <: %"  c.value = {c.value}\n"

  assert(c.name == "config" && c.value == 25)
  if c.name == "config" && c.value == 25 {
    <: "  PASS: class with expr default\n"
  }
}

function TestClassWithArrayDefault() {
  <: "\nTest class with array default:\n"

  class Collection {
    items = [1, 2, 3]
  }

  col = Collection()
  <: %"  col.items = {col.items}\n"
  <: %"  col.items[0] = {col.items[0]}\n"

  assert(col.items[0] == 1 && col.items[1] == 2 && col.items[2] == 3)
  if col.items[0] == 1 && col.items[1] == 2 && col.items[2] == 3 {
    <: "  PASS: class with array default\n"
  }
}

function TestClassWithStringDefault() {
  <: "\nTest class with string expression default:\n"

  class Message {
    prefix = "Hello, "
    suffix = " World!"
    full = "prefix + suffix"
  }

  m = Message()
  <: %"  m.prefix = {m.prefix}\n"
  <: %"  m.suffix = {m.suffix}\n"

  assert(m.prefix == "Hello, " && m.suffix == " World!")
  if m.prefix == "Hello, " && m.suffix == " World!" {
    <: "  PASS: class with string default\n"
  }
}

<: "=== Class Expression Default Tests ===\n"
TestClassWithClassAttrDefault()
TestClassWithExprDefault()
TestClassWithArrayDefault()
TestClassWithStringDefault()
<: "\n=== All Tests Completed ===\n"