# A same-module grandchild of a cross-module base drops the inherited default
# during same-class construction. The chain is Base (other file) -> Derived
# (this file) -> Grand (this file): Grand's own method constructing Grand()
# misread the inherited void default as missing. Expected: construction
# succeeds through the whole chain.
import recursive_default_base.Base as Base

class Derived(Base) {
    function Tag() {
        return 1
    }
}

class Grand(Derived) {
    function MakeGrand() {
        return Grand()
    }
}

assert(type(Grand().MakeGrand()).name == "Grand")
assert(Grand().Tag() == 1)
