#!al
# method with parameters
class C {
  x = 0
  function SetX(v) { this.x = v }
}
c = C()
c.SetX(42)
assert(c.x == 42)
<: "PASS: method with params\n"
