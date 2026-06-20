#!al
# §7.5.4: method with parameters
class C {
  x = 0
  function setX(v) { this.x = v }
}
c = C()
c.setX(42)
assert(c.x == 42)
<: "PASS: §7.5.4 method with params\n"
