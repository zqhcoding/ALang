#!al
# §7.5.1: method definition
class C {
  function M() { return 42 }
}
c = C()
assert(c.M() == 42)
<: "PASS: §7.5.1 method definition\n"
