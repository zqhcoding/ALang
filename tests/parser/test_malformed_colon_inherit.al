#!al
# Guard: colon-inheritance `class B : A` is NOT SPEC syntax (§7.9.1 uses
# `class Child(Parent)`). The parser rejects it fatally (exit 1) with
# "invalid class definition" — pinned here.
class B : A {
  v = 1
}
b = B()
<: "unreachable"
