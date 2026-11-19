#!al
# explicit parent method call -- Base.method()
class A {
  function F() { return "A" }
}
class B(A) {
  function F() { return "B" + A.F() }
}
b = B()
assert(b.F() == "BA")
<: "PASS: parent method call\n"
