#!al
# class attributes with default values
class Point {
  x = 0
  y = 0
}
p = Point()
assert(p.x == 0 && p.y == 0)
<: "PASS: class attributes\n"
