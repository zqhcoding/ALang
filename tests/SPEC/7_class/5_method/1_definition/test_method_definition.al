#!al
# method definition
class C {
  function M() { return 42 }
}
c = C()
assert(c.M() == 42)
<: "PASS: method definition\n"
