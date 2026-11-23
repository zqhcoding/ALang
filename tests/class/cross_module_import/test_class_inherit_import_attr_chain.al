# Guard: transitive cross-module inheritance of a non-literal attribute
# initializer. The entry unit's Mid inherits pitch from the imported Base
# (marker emitted), and Sub inherits it from the same-module Mid (marker
# carried and remapped). At instantiation the marker walks the chain and
# evaluates the declaring ancestor's segment in the ancestor's module
# context: both instances must see 42.
import class_inherit_import_attr_lib.Base as Base

class Mid(Base) {
}

class Sub(Mid) {
}

m = Mid()
assert(m.Get() == 42, "Mid pitch expected 42, got " + str(m.Get()))
s = Sub()
assert(s.Get() == 42, "Sub pitch expected 42, got " + str(s.Get()))
<: "cross-module inherited attribute initializer (same-unit chain) ok"
