# Test: cross-module class instantiation with positional init args

import cls_with_args

# Direct module access with args
p1 = cls_with_args.Point(10, 20)
assert(p1.GetX() == 10, "Point x via direct module with args")
assert(p1.GetY() == 20, "Point y via direct module with args")
assert(p1.Sum() == 30, "Point sum via direct module with args")

# Symbol import with args
import cls_with_args.Point
p2 = Point(3, 4)
assert(p2.GetX() == 3, "Point x via symbol import with args")
assert(p2.GetY() == 4, "Point y via symbol import with args")
assert(p2.Sum() == 7, "Point sum via symbol import with args")

# No-arg instantiation (use defaults)
p3 = cls_with_args.Point()
assert(p3.GetX() == 0, "Point x default via direct module")
assert(p3.GetY() == 0, "Point y default via direct module")

p4 = Point()
assert(p4.GetX() == 0, "Point x default via symbol import")
assert(p4.GetY() == 0, "Point y default via symbol import")

<: "All class with args tests passed\n"
