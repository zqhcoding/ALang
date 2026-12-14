# Fixture module for the closure-binding stability guard. makeProbe defines
# a local 'x' that the class-attribute closures capture: the capture binds
# the defining function's frame slot at class-definition time (compile-time
# capture source), so reads and extern writes round-trip through that
# binding, not through the module attribute of the same name.
func makeProbe() {
    x = 1

    class Probe {
        get = func() {
            return x
        }
        set = func(v) {
            extern x
            x = v
            return v
        }
    }

    return Probe
}

# makeAttrProbe defines NO binding for the name it reads: the closures
# resolve it through the module tier on every access (live view of the
# module attribute set from outside), with no captured storage pointer that
# a rehash could invalidate.
func makeAttrProbe() {
    class AttrProbe {
        get = func() {
            return attrName
        }
        set = func(v) {
            extern attrName
            attrName = v
            return v
        }
    }

    return AttrProbe
}
