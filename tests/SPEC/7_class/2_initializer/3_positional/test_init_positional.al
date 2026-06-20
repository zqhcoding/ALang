#!al
# §7.2.3: positional initializer — Point(5, 3)
class Point {
  x = 0
  y = 0
}
p = Point(5, 3)
assert(p.x == 5 && p.y == 3)
<: "PASS: §7.2.3 positional initializer\n"
