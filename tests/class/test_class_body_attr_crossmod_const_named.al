# Guard: named construction of a class whose body initializer references a
# cross-module constant. The named-argument mapping reads the class's
# attribute table (cap only) -- the member access's last segment (CAP) must
# not appear as a required attribute.
import class_body_attr_crossmod_const_lib as lib

class Direct {
    cap = lib.CAP
}

d = Direct(cap=9)
assert(d.cap == 9, "named override expected 9, got " + str(d.cap))

d2 = Direct()
assert(d2.cap == 7, "zero-arg construction expected the initializer default 7, got " + str(d2.cap))

<: "named construction with cross-module member-access initializer ok"
