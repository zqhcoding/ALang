#!al
# §7.9.4: explicit parent method call — Base.method()
class A {
  function F() { return "A" }
}
class B(A) {
  function F() { return "B" + A.F() }
}
b = B()
assert(b.F() == "BA")
<: "PASS: §7.9.4 parent method call\n"
