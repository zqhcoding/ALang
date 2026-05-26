#!al
# Test cls keyword for nested class definition

function test_cls_nested_class() {
  <: "Test cls keyword for nested class:\n"

  cls Outer {
    outer_val = 10
    cls Inner {
      inner_val = 20
    }
    inner = Inner()
  }

  o = Outer()
  <: f"  o.outer_val = {o.outer_val}\n"
  <: f"  o.inner.inner_val = {o.inner.inner_val}\n"

  assert(o.outer_val == 10 && o.inner.inner_val == 20)
  if o.outer_val == 10 && o.inner.inner_val == 20 {
    <: "  PASS: cls nested class\n"
  }
}

function test_mixed_class_cls_nested() {
  <: "\nTest mixed class and cls keywords:\n"

  class Container {
    container_val = 100
    cls Item {
      item_val = 50
    }
    item = Item()
  }

  c = Container()
  <: f"  c.container_val = {c.container_val}\n"
  <: f"  c.item.item_val = {c.item.item_val}\n"

  assert(c.container_val == 100 && c.item.item_val == 50)
  if c.container_val == 100 && c.item.item_val == 50 {
    <: "  PASS: mixed class cls nested\n"
  }
}

<: "=== cls Nested Class Tests ===\n"
test_cls_nested_class()
test_mixed_class_cls_nested()
<: "\n=== All Tests Completed ===\n"