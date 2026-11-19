#!al
# method with return value
class C {
  function Add(a, b) { return a + b }
}
c = C()
assert(c.Add(3, 4) == 7)
<: "PASS: method return value\n"
