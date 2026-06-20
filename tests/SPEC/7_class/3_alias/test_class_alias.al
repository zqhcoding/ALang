#!al
# §7.3: class alias — MyClass = SomeClass
class Point { x = 0 }
Pt = Point
p = Pt()
assert(p.x == 0)
<: "PASS: §7.3 class alias\n"
