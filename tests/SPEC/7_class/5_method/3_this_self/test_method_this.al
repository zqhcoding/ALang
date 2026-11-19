#!al
# this/self keyword in methods
class C {
  x = 10
  function GetX() { return this.x }
}
c = C()
assert(c.GetX() == 10)

class D {
  x = 5
  function GetX() { return self.x }
}
d = D()
assert(d.GetX() == 5)
<: "PASS: this/self keyword\n"
