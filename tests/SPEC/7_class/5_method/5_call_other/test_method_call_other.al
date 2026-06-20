#!al
# §7.5.5: method calling another method on same object
class C {
  function a() { return 5 }
  function b() { return this.a() + 3 }
}
c = C()
assert(c.b() == 8)
<: "PASS: §7.5.5 method calling other method\n"
