#!al
# attribute and method overriding
class A {
  x = 1
  function F() { return "A" }
}
class B(A) {
  x = 2
  function F() { return "B" }
}
b = B()
assert(b.x == 2 && b.F() == "B")
<: "PASS: override\n"
