#!al
# Test inheritance chain with nested classes
# Inherited methods can access nested classes from parent class (like Python, Java, C++)

class BaseWithNested {
  BaseVal = 10

  class NestedInBase {
    NestedVal = 20
  }

  function GetNested() {
    return NestedInBase()
  }
}

class DerivedFromBase(BaseWithNested) {
  DerivedVal = 30

  function combined() {
    n = this.GetNested()
    return this.BaseVal + this.DerivedVal + n.NestedVal
  }
}

function TestParentNestedClass() {
  <: "Test parent class nested class:\n"

  b = BaseWithNested()
  <: %"  base_val = {b.BaseVal}\n"

  n = b.GetNested()
  <: %"  nested_val = {n.NestedVal}\n"

  <: "  PASS: parent class nested class\n"
}

function TestInheritanceChain() {
  <: "\nTest inheritance chain with nested classes:\n"

  d = DerivedFromBase()
  <: %"  base_val = {d.BaseVal}\n"
  <: %"  derived_val = {d.DerivedVal}\n"

  n = d.GetNested()
  <: %"  nested_val = {n.NestedVal}\n"

  total = d.combined()
  <: %"  combined = {total}\n"

  assert(total == 60)
  if total == 60 {
    <: "  PASS: inheritance chain\n"
  }
}

TestParentNestedClass()
TestInheritanceChain()