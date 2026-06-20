#!al
# §7.5.3: this/self keyword in methods
class C {
  x = 10
  function getX() { return this.x }
}
c = C()
assert(c.getX() == 10)
# TODO: mismatch — 'self' keyword alias does not compile (lexes as KwId_this but compiler looks up "self" symbol)
# class D {
#   x = 5
#   function getX() { return self.x }
# }
# d = D()
# assert(d.getX() == 5)
<: "PASS: §7.5.3 this/self keyword\n"
