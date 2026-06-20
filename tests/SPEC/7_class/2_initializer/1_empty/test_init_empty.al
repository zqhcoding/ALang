#!al
# §7.2.1: empty initializer — all defaults
class Point {
  x = 0
  y = 0
}
p = Point()
assert(p.x == 0 && p.y == 0)
<: "PASS: §7.2.1 empty initializer\n"
