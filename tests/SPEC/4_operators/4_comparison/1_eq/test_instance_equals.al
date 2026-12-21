#!al
# SPEC 4.2: class instances compare by identity unless the left operand's
# class defines __equals, which then decides == and !=.
class Pair {
  _a = 0
  _b = 0
  function Set(a, b) {
    _a = a
    _b = b
  }
  function __equals(other) {
    return _a == other._a && _b == other._b
  }
}
class Bare {}

p = Pair()
p.Set(1, 2)
q = Pair()
q.Set(1, 2)
assert(p == q, "instances with equal values compare equal")
assert(!(p != q), "!= negates __equals")
x = Bare()
y = Bare()
assert(x == x, "an instance equals itself without __equals")
assert(x != y, "instances without __equals compare by identity")
assert(x != q, "a left operand without __equals ignores the right operand's method")
<: "PASS: instance equality\n"
