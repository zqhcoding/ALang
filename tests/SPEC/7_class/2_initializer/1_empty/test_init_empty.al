#!al
# empty initializer -- all defaults
class Point {
  x = 0
  y = 0
}
p = Point()
assert(p.x == 0 && p.y == 0)
<: "PASS: empty initializer\n"
