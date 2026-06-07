#!al
# Test cls keyword for nested class definition

function TestClsNestedClass() {
  <: "Test cls keyword for nested class:\n"

  cls Outer {
    OuterVal = 10
    cls Inner {
      InnerVal = 20
    }
    inner = Inner()
  }

  o = Outer()
  <: %"  o.outer_val = {o.OuterVal}\n"
  <: %"  o.inner.inner_val = {o.inner.InnerVal}\n"

  assert(o.OuterVal == 10 && o.inner.InnerVal == 20)
  if o.OuterVal == 10 && o.inner.InnerVal == 20 {
    <: "  PASS: cls nested class\n"
  }
}

function TestMixedClassClsNested() {
  <: "\nTest mixed class and cls keywords:\n"

  class Container {
    ContainerVal = 100
    cls Item {
      ItemVal = 50
    }
    item = Item()
  }

  c = Container()
  <: %"  c.container_val = {c.ContainerVal}\n"
  <: %"  c.item.item_val = {c.item.ItemVal}\n"

  assert(c.ContainerVal == 100 && c.item.ItemVal == 50)
  if c.ContainerVal == 100 && c.item.ItemVal == 50 {
    <: "  PASS: mixed class cls nested\n"
  }
}

<: "=== cls Nested Class Tests ===\n"
TestClsNestedClass()
TestMixedClassClsNested()
<: "\n=== All Tests Completed ===\n"