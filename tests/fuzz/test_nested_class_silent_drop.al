# Guard (class semantics, spec 7.5.6): nested classes are supported --
# they live in the enclosing class's lexical scope, not as class
# attributes. hasattr(A, "B") is false by design (a nested class is not
# an attribute); the class is reachable from the enclosing class's
# methods and attribute initializers, including the empty-bodied shape
# `class B {}` and attribute-position instantiation. The earlier filing
# misread the false hasattr as a silent drop.
class A {
  class B {
    x = 5
  }
  b = B()          # attribute initializer sees the nested class
  function MakeB() {
    return B()     # method body sees the nested class
  }
}
a = A()
assert(a.b.x == 5, "attribute initializer instantiates the nested class")
assert(a.MakeB().x == 5, "method instantiates the nested class")
assert(str(type(a.MakeB())) == "B", "nested class keeps its own name")
assert(!hasattr(A, "B"), "nested class is lexical scope, not an attribute")

class Empty {
  class Bare {}    # empty-bodied nested class compiles and instantiates
  function Make() {
    return Bare()
  }
}
assert(str(type(Empty().Make())) == "Bare", "empty nested class usable")
print("nested class guard ok")
