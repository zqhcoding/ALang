#!al
# Test nested class definitions

function TestNestedClassDefinition() {
  <: "Test nested class inside class:\n"

  class Outer {
    OuterVal = 10

    class Inner {
      InnerVal = 20
    }

    inner = Inner()
  }

  o = Outer()
  <: %"  o.outer_val = {o.OuterVal}\n"
  <: %"  o.inner.inner_val = {o.inner.InnerVal}\n"

  <: "  PASS: nested class definition\n"
}

function TestNestedClassMethod() {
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

  <: %"  items[0].get() = {c.items[0].get()}\n"

  <: "  PASS: nested class with methods\n"
}

function TestDeepNestedClass() {
  <: "\nTest deeply nested class:\n"

  class Level1 {
    l1 = 1

    class Level2 {
      l2 = 2

      class Level3 {
        l3 = 3
      }

      L3Obj = Level3()
    }

    L2Obj = Level2()
  }

  l1 = Level1()
  <: %"  l1.l1 = {l1.l1}\n"
  <: %"  l1.l2_obj.l2 = {l1.L2Obj.l2}\n"
  <: %"  l1.l2_obj.l3_obj.l3 = {l1.L2Obj.L3Obj.l3}\n"

  <: "  PASS: deeply nested class\n"
}

function TestNestedClassInstances() {
  <: "\nTest multiple instances of nested class:\n"

  class Factory {
    class Product {
      id = 0
    }

    function CreateProducts() {
      p1 = Product()
      p2 = Product()
      p1.id = 1
      p2.id = 2
      return [p1, p2]
    }
  }

  f = Factory()
  products = f.CreateProducts()

  <: %"  product[0].id = {products[0].id}\n"
  <: %"  product[1].id = {products[1].id}\n"

  <: "  PASS: nested class instances\n"
}

function TestNestedClassAsParam() {
  <: "\nTest nested class object as parameter:\n"

  class Wrapper {
    class Inner {
      data = 100
    }

    InnerObj = Inner()
  }

  function ProcessInner(i) {
    return i.data * 10
  }

  w = Wrapper()
  result = ProcessInner(w.InnerObj)
  <: %"  result = {result}\n"

  <: "  PASS: nested class as param\n"
}

function TestNestedInFunction() {
  <: "\nTest class defined in function:\n"

  function CreateWrapper() {
    class LocalClass {
      val = 50
    }
    obj = LocalClass()
    return obj
  }

  obj = CreateWrapper()
  <: %"  obj.val = {obj.val}\n"

  <: "  PASS: class in function\n"
}

<: "=== Nested Class Tests ===\n"
TestNestedClassDefinition()
TestNestedClassMethod()
TestDeepNestedClass()
TestNestedClassInstances()
TestNestedClassAsParam()
TestNestedInFunction()
<: "\n=== All Tests Completed ===\n"