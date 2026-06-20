#!al
# §7.2.2: named initializer — Point(x=5, y=3)
class Point {
  x = 0
  y = 0
}
p = Point(x=5, y=3)
assert(p.x == 5 && p.y == 3)
<: "PASS: §7.2.2 named initializer\n"
