#!al
# §7.9.4: explicit parent method call — Base.method()
class A {
  function f() { return "A" }
}
class B(A) {
  function f() { return "B" + A.f() }
}
b = B()
assert(b.f() == "BA")
<: "PASS: §7.9.4 parent method call\n"
