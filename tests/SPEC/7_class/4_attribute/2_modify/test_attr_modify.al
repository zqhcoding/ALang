#!al
# modifying attributes
class Point { x = 0 }
p = Point()
p.x = 42
assert(p.x == 42)
# a void store clears the slot to the void value; the attribute stays
# declared until delattr, so every read surface sees void
p.x = void
assert(p.x == void)
assert(getattr(p, "x") == void)
assert(hasattr(p, "x"))
m = vars(p)
assert(m.contains("x"))
assert(m["x"] == void)
# reassignment restores a real value
p.x = 7
assert(p.x == 7)
<: "PASS: attribute modify\n"
