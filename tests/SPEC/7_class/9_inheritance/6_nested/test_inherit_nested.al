#!al
# §7.9.6: nested class inheritance
# Spec: subclasses inherit nested classes from parents.
# Inherited methods can access the parent's nested classes.
class A {
  class Inner { val = 5 }
  function MakeInner() { return Inner() }
}
class B(A) { }
b = B()
inner = b.MakeInner()
assert(inner.val == 5)

# Spec example pattern
class BaseWithNested {
  base_val = 10
  class NestedInBase {
    nested_val = 20
  }
  function GetNested() { return NestedInBase() }
}
class DerivedFromBase(BaseWithNested) {
  derived_val = 30
  function Combined() {
    n = this.GetNested()
    return this.base_val + this.derived_val + n.nested_val
  }
}
d = DerivedFromBase()
assert(d.GetNested().nested_val == 20)
assert(d.Combined() == 60)
<: "PASS: §7.9.6 nested inheritance\n"
