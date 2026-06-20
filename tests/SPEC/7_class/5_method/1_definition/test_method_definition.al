#!al
# §7.5.1: method definition
class C {
  function m() { return 42 }
}
c = C()
assert(c.m() == 42)
<: "PASS: §7.5.1 method definition\n"
