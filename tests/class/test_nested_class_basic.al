#!al
# Test basic nested class functionality

function TestSimpleNestedClass() {
  <: "Test simple nested class:\n"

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

  assert(o.OuterVal == 10 && o.inner.InnerVal == 20)
  if o.OuterVal == 10 && o.inner.InnerVal == 20 {
    <: "  PASS: simple nested class\n"
  }
}

function TestNestedClassWithOuterAttr() {
  <: "\nTest nested class with outer attribute:\n"

  class Container {
    OuterVal = 100
    class Item {
      ItemVal = 50
    }
    item = Item()
  }

  c = Container()
  <: %"  c.outer_val = {c.OuterVal}\n"
  <: %"  c.item.item_val = {c.item.ItemVal}\n"

  assert(c.OuterVal == 100 && c.item.ItemVal == 50)
  if c.OuterVal == 100 && c.item.ItemVal == 50 {
    <: "  PASS: nested class with outer attr\n"
  }
}

function TestMultipleNestedClasses() {
  <: "\nTest multiple nested classes:\n"

  class Factory {
    FactoryId = 1
    class ProductA {
      type = "A"
    }
    class ProductB {
      type = "B"
    }
    ProdA = ProductA()
    ProdB = ProductB()
  }

  f = Factory()
  <: %"  f.factory_id = {f.FactoryId}\n"
  <: %"  f.prod_a.type = {f.ProdA.type}\n"
  <: %"  f.prod_b.type = {f.ProdB.type}\n"

  assert(f.FactoryId == 1 && f.ProdA.type == "A" && f.ProdB.type == "B")
  if f.FactoryId == 1 && f.ProdA.type == "A" && f.ProdB.type == "B" {
    <: "  PASS: multiple nested classes\n"
  }
}

function TestNestedClassDifferentDefaults() {
  <: "\nTest nested class with different default values:\n"

  class Parent {
    ParentName = "default_parent"
    class Child {
      ChildName = "default_child"
      ChildAge = 0
    }
    child = Child()
  }

  p = Parent()
  <: %"  p.parent_name = {p.ParentName}\n"
  <: %"  p.child.child_name = {p.child.ChildName}\n"
  <: %"  p.child.child_age = {p.child.ChildAge}\n"

  assert(p.ParentName == "default_parent" && p.child.ChildName == "default_child" && p.child.ChildAge == 0)
  if p.ParentName == "default_parent" && p.child.ChildName == "default_child" && p.child.ChildAge == 0 {
    <: "  PASS: nested class different defaults\n"
  }
}

function TestNestedClassInFunction() {
  <: "\nTest nested class defined in function:\n"

  function CreateOuter() {
    class Outer {
      OuterVal = 5
      class Inner {
        InnerVal = 10
      }
      inner = Inner()
    }
    o = Outer()
    return o.OuterVal + o.inner.InnerVal
  }

  result = CreateOuter()
  <: %"  result = {result}\n"

  assert(result == 15)
  if result == 15 {
    <: "  PASS: nested class in function\n"
  }
}

function TestNestedClassAccessChain() {
  <: "\nTest nested class access chain:\n"

  class Root {
    RootVal = 1
    class Level1 {
      L1Val = 2
      class Level2 {
        L2Val = 3
      }
      l2 = Level2()
    }
    l1 = Level1()
  }

  r = Root()
  <: %"  r.root_val = {r.RootVal}\n"
  <: %"  r.l1.l1_val = {r.l1.L1Val}\n"
  <: %"  r.l1.l2.l2_val = {r.l1.l2.L2Val}\n"

  assert(r.RootVal == 1 && r.l1.L1Val == 2 && r.l1.l2.L2Val == 3)
  if r.RootVal == 1 && r.l1.L1Val == 2 && r.l1.l2.L2Val == 3 {
    <: "  PASS: nested class access chain\n"
  }
}

<: "=== Basic Nested Class Tests ===\n"
TestSimpleNestedClass()
TestNestedClassWithOuterAttr()
TestMultipleNestedClasses()
TestNestedClassDifferentDefaults()
TestNestedClassInFunction()
TestNestedClassAccessChain()
<: "\n=== All Tests Completed ===\n"