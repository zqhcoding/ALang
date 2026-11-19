#!al
# nested attribute access (object in object)
class Inner { val = 5 }
class Outer { inner = Inner() }
o = Outer()
assert(o.inner.val == 5)
<: "PASS: nested attribute\n"
