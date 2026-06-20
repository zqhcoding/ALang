#!al
# §7.1.2: class attributes with default values
class Point {
  x = 0
  y = 0
}
p = Point()
assert(p.x == 0 && p.y == 0)
<: "PASS: §7.1.2 class attributes\n"
