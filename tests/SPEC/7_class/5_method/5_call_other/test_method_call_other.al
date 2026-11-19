#!al
# method calling another method on same object
class C {
  function A() { return 5 }
  function B() { return this.A() + 3 }
}
c = C()
assert(c.B() == 8)
<: "PASS: method calling other method\n"
