#!al
# §7.4.2: modifying attributes
class Point { x = 0 }
p = Point()
p.x = 42
assert(p.x == 42)
<: "PASS: §7.4.2 attribute modify\n"
