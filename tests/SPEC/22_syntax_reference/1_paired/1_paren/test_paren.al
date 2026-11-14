#!al
# SPEC 21.3.1: `()` -- grouping, calls, initializers; (expr) is NOT a list

# expression grouping changes precedence
assert((2 + 3) * 4 == 20)
assert(2 + 3 * 4 == 14)

# function parameter list + call
function Add(a, b) {
  return a + b
}
assert(Add(1, 2) == 3)

# class/object initialization: positional, named, empty
class Point {
  x = 0
  y = 0
}
p = Point(5, 3)
assert(p.x == 5 && p.y == 3)
p2 = Point(x=7, y=8)
assert(p2.x == 7 && p2.y == 8)
p3 = Point()
assert(p3.x == 0 && p3.y == 0)

# (expr) is expression grouping, not a single-element list
v = (42)
assert(v == 42)
assert(type(v) == type(1))
lst = [42]
assert(lst.len == 1)

# control-flow conditions do not require parens; written parens are plain grouping
x = 10
if (x > 5) {
  assert(true)
}
if x > 5 {
  assert(true)
}

<: "PASS: §21.3.1 parentheses"
