#!al
# §7.5.2: method with return value
class C {
  function add(a, b) { return a + b }
}
c = C()
assert(c.add(3, 4) == 7)
<: "PASS: §7.5.2 method return value\n"
