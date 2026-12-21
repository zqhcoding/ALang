#!al
# SPEC 7.10: __equals is a conventional method name; defining it makes the
# class's instances compare through it, and it may read the other instance's
# private members like any method of the class.
class Box {
  _v = 0
  function Set(v) { _v = v }
  function __equals(other) { return _v == other._v }
}

a = Box()
a.Set(3)
b = Box()
b.Set(3)
assert(a == b, "__equals decides the comparison")
assert(a != Box(), "a different value compares different")
<: "PASS: __equals convention\n"
