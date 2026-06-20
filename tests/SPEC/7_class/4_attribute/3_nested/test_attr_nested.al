#!al
# §7.4.3: nested attribute access (object in object)
class Inner { val = 5 }
class Outer { inner = Inner() }
o = Outer()
assert(o.inner.val == 5)
<: "PASS: §7.4.3 nested attribute\n"
