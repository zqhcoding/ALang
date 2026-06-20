#!al
# §7.1.3: independent instances
class Point { x = 0 }
a = Point()
b = Point()
a.x = 5
assert(a.x == 5 && b.x == 0)
<: "PASS: §7.1.3 instance independence\n"
