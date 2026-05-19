#!al
# Test nested class definitions

function test_nested_class_definition() {
  <: "Test nested class inside class:\n"

  class Outer {
    outer_val = 10

    class Inner {
      inner_val = 20
    }

    inner = Inner()
  }

  o = Outer()
  <: f"  o.outer_val = {o.outer_val}\n"
  <: f"  o.inner.inner_val = {o.inner.inner_val}\n"

  <: "  PASS: nested class definition\n"
}

function test_nested_class_method() {
  <: "\nTest nested class with methods:\n"

  class Container {
    class Item {
      value = 0

      function get() {
        return this.value
      }
    }

    items = [Item(), Item()]

    function setup() {
      this.items[0].value = 100
      this.items[1].value = 200
    }
  }

  c = Container()
  c.setup()

  <: f"  items[0].get() = {c.items[0].get()}\n"

  <: "  PASS: nested class with methods\n"
}

function test_deep_nested_class() {
  <: "\nTest deeply nested class:\n"

  class Level1 {
    l1 = 1

    class Level2 {
      l2 = 2

      class Level3 {
        l3 = 3
      }

      l3_obj = Level3()
    }

    l2_obj = Level2()
  }

  l1 = Level1()
  <: f"  l1.l1 = {l1.l1}\n"
  <: f"  l1.l2_obj.l2 = {l1.l2_obj.l2}\n"
  <: f"  l1.l2_obj.l3_obj.l3 = {l1.l2_obj.l3_obj.l3}\n"

  <: "  PASS: deeply nested class\n"
}

function test_nested_class_instances() {
  <: "\nTest multiple instances of nested class:\n"

  class Factory {
    class Product {
      id = 0
    }

    function create_products() {
      p1 = Product()
      p2 = Product()
      p1.id = 1
      p2.id = 2
      return [p1, p2]
    }
  }

  f = Factory()
  products = f.create_products()

  <: f"  product[0].id = {products[0].id}\n"
  <: f"  product[1].id = {products[1].id}\n"

  <: "  PASS: nested class instances\n"
}

function test_nested_class_as_param() {
  <: "\nTest nested class object as parameter:\n"

  class Wrapper {
    class Inner {
      data = 100
    }

    inner_obj = Inner()
  }

  function process_inner(i) {
    return i.data * 10
  }

  w = Wrapper()
  result = process_inner(w.inner_obj)
  <: f"  result = {result}\n"

  <: "  PASS: nested class as param\n"
}

function test_nested_in_function() {
  <: "\nTest class defined in function:\n"

  function create_wrapper() {
    class LocalClass {
      val = 50
    }
    obj = LocalClass()
    return obj
  }

  obj = create_wrapper()
  <: f"  obj.val = {obj.val}\n"

  <: "  PASS: class in function\n"
}

<: "=== Nested Class Tests ===\n"
test_nested_class_definition()
test_nested_class_method()
test_deep_nested_class()
test_nested_class_instances()
test_nested_class_as_param()
test_nested_in_function()
<: "\n=== All Tests Completed ===\n"