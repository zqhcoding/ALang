#!al
# Test inheritance chain with nested classes
# Inherited methods can access nested classes from parent class (like Python, Java, C++)

class BaseWithNested {
  base_val = 10

  class NestedInBase {
    nested_val = 20
  }

  function get_nested() {
    return NestedInBase()
  }
}

class DerivedFromBase(BaseWithNested) {
  derived_val = 30

  function combined() {
    n = this.get_nested()
    return this.base_val + this.derived_val + n.nested_val
  }
}

function test_parent_nested_class() {
  <: "Test parent class nested class:\n"

  b = BaseWithNested()
  <: %"  base_val = {b.base_val}\n"

  n = b.get_nested()
  <: %"  nested_val = {n.nested_val}\n"

  <: "  PASS: parent class nested class\n"
}

function test_inheritance_chain() {
  <: "\nTest inheritance chain with nested classes:\n"

  d = DerivedFromBase()
  <: %"  base_val = {d.base_val}\n"
  <: %"  derived_val = {d.derived_val}\n"

  n = d.get_nested()
  <: %"  nested_val = {n.nested_val}\n"

  total = d.combined()
  <: %"  combined = {total}\n"

  assert(total == 60)
  if total == 60 {
    <: "  PASS: inheritance chain\n"
  }
}

test_parent_nested_class()
test_inheritance_chain()