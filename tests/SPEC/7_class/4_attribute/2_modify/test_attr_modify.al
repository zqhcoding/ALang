#!al
# modifying attributes
class Point { x = 0 }
p = Point()
p.x = 42
assert(p.x == 42)
<: "PASS: attribute modify\n"
