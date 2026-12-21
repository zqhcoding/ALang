#!al
# SPEC 7.10: a method reaches the private members of another instance whose
# class chain contains the method's own class.
class Base {
  _value = 0

  function Set(v) { _value = v }
  function Get() { return _value }

  function CopyFrom(other : Base) {
    _value = other._value
    return _value
  }
}

class Derived(Base) {
}

a = Base()
b = Base()
b.Set(7)
assert(a.CopyFrom(b) == 7, "same-class private read through an annotated parameter")
d = Derived()
d.Set(9)
assert(a.CopyFrom(d) == 9, "a base-class method reads a subclass instance")
<: "PASS: same-class private access\n"
