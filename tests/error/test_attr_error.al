#!al
# Test: attribute access errors (non-existent attr, attr on non-object)
class Point { x = 10 }
p = Point()
val = p.y
