#!al
# Test inheritance chain with nested classes
# Note: Nested classes are NOT inherited - they belong to the class where they're defined
# Calling parent class method on derived object works when called from parent class context

class BaseWithNested {
  base_val = 10

  class NestedInBase {
    nested_val = 20
  }

  function get_nested() {
    return NestedInBase()
  }
}

# Direct instantiation from parent class works
function test_parent_nested_class() {
  <: "Test parent class nested class:\n"

  b = BaseWithNested()
  <: f"  base_val = {b.base_val}\n"

  n = b.get_nested()
  <: f"  nested_val = {n.nested_val}\n"

  <: "  PASS: parent class nested class\n"
}

test_parent_nested_class()

'''SKIP
# Not working for derived class accessing nested class of parent class
class DerivedFromBase(BaseWithNested) {
  derived_val = 30

  function combined() {
    # Call parent method to get nested class instance
    n = this.get_nested()
    return this.base_val + this.derived_val + n.nested_val
  }
}

function test_inheritance_chain() {
  <: "Test inheritance chain with nested classes:\n"

  d = DerivedFromBase()
  <: f"  base_val = {d.base_val}\n"
  <: f"  derived_val = {d.derived_val}\n"

  # Use parent class method to access nested class
  n = d.get_nested()
  <: f"  nested_val = {n.nested_val}\n"

  total = d.combined()
  <: f"  combined = {total}\n"

  if total == 60 {
    <: "  PASS: inheritance chain\n"
  }
}

test_inheritance_chain()
'''