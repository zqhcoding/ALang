#!al
# §7.5.5: method calling another method on same object
class C {
  function A() { return 5 }
  function B() { return this.A() + 3 }
}
c = C()
assert(c.B() == 8)
<: "PASS: §7.5.5 method calling other method\n"
