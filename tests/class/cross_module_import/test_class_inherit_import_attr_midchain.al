# Guard: two consecutive cross-module hops of a non-literal attribute
# initializer. The entry subclass and the middle library class must both
# resolve pitch under the declaring unit's module semantics (42), never by
# re-resolving the initializer's symbol offset in the instantiating unit.
import class_inherit_import_attr_midlib.MidLib as MidLib

class Sub(MidLib) {
}

m = MidLib()
assert(m.Get() == 42, "MidLib pitch expected 42, got " + str(m.Get()))
s = Sub()
assert(s.Get() == 42, "Sub pitch expected 42, got " + str(s.Get()))
<: "cross-module inherited attribute initializer (cross-unit chain) ok"
