#!al
# Test basic nested class functionality

function test_simple_nested_class() {
  <: "Test simple nested class:\n"

  class Outer {
    outer_val = 10
    class Inner {
      inner_val = 20
    }
    inner = Inner()
  }

  o = Outer()
  <: %"  o.outer_val = {o.outer_val}\n"
  <: %"  o.inner.inner_val = {o.inner.inner_val}\n"

  assert(o.outer_val == 10 && o.inner.inner_val == 20)
  if o.outer_val == 10 && o.inner.inner_val == 20 {
    <: "  PASS: simple nested class\n"
  }
}

function test_nested_class_with_outer_attr() {
  <: "\nTest nested class with outer attribute:\n"

  class Container {
    outer_val = 100
    class Item {
      item_val = 50
    }
    item = Item()
  }

  c = Container()
  <: %"  c.outer_val = {c.outer_val}\n"
  <: %"  c.item.item_val = {c.item.item_val}\n"

  assert(c.outer_val == 100 && c.item.item_val == 50)
  if c.outer_val == 100 && c.item.item_val == 50 {
    <: "  PASS: nested class with outer attr\n"
  }
}

function test_multiple_nested_classes() {
  <: "\nTest multiple nested classes:\n"

  class Factory {
    factory_id = 1
    class ProductA {
      type = "A"
    }
    class ProductB {
      type = "B"
    }
    prod_a = ProductA()
    prod_b = ProductB()
  }

  f = Factory()
  <: %"  f.factory_id = {f.factory_id}\n"
  <: %"  f.prod_a.type = {f.prod_a.type}\n"
  <: %"  f.prod_b.type = {f.prod_b.type}\n"

  assert(f.factory_id == 1 && f.prod_a.type == "A" && f.prod_b.type == "B")
  if f.factory_id == 1 && f.prod_a.type == "A" && f.prod_b.type == "B" {
    <: "  PASS: multiple nested classes\n"
  }
}

function test_nested_class_different_defaults() {
  <: "\nTest nested class with different default values:\n"

  class Parent {
    parent_name = "default_parent"
    class Child {
      child_name = "default_child"
      child_age = 0
    }
    child = Child()
  }

  p = Parent()
  <: %"  p.parent_name = {p.parent_name}\n"
  <: %"  p.child.child_name = {p.child.child_name}\n"
  <: %"  p.child.child_age = {p.child.child_age}\n"

  assert(p.parent_name == "default_parent" && p.child.child_name == "default_child" && p.child.child_age == 0)
  if p.parent_name == "default_parent" && p.child.child_name == "default_child" && p.child.child_age == 0 {
    <: "  PASS: nested class different defaults\n"
  }
}

function test_nested_class_in_function() {
  <: "\nTest nested class defined in function:\n"

  function create_outer() {
    class Outer {
      outer_val = 5
      class Inner {
        inner_val = 10
      }
      inner = Inner()
    }
    o = Outer()
    return o.outer_val + o.inner.inner_val
  }

  result = create_outer()
  <: %"  result = {result}\n"

  assert(result == 15)
  if result == 15 {
    <: "  PASS: nested class in function\n"
  }
}

function test_nested_class_access_chain() {
  <: "\nTest nested class access chain:\n"

  class Root {
    root_val = 1
    class Level1 {
      l1_val = 2
      class Level2 {
        l2_val = 3
      }
      l2 = Level2()
    }
    l1 = Level1()
  }

  r = Root()
  <: %"  r.root_val = {r.root_val}\n"
  <: %"  r.l1.l1_val = {r.l1.l1_val}\n"
  <: %"  r.l1.l2.l2_val = {r.l1.l2.l2_val}\n"

  assert(r.root_val == 1 && r.l1.l1_val == 2 && r.l1.l2.l2_val == 3)
  if r.root_val == 1 && r.l1.l1_val == 2 && r.l1.l2.l2_val == 3 {
    <: "  PASS: nested class access chain\n"
  }
}

<: "=== Basic Nested Class Tests ===\n"
test_simple_nested_class()
test_nested_class_with_outer_attr()
test_multiple_nested_classes()
test_nested_class_different_defaults()
test_nested_class_in_function()
test_nested_class_access_chain()
<: "\n=== All Tests Completed ===\n"