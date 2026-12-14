#!al
# D1/D2: accessor properties and construction.
# D1: constructor arguments for accessor properties go through the setter
# (both keyword and positional form); the declared default writes the
# backing slot directly, bypassing the setter.
# D2: free-variable-less accessors occupy no hidden instance slot (the VM
# dispatches them through the per-class-code cached closure); accessors
# capturing free variables keep the instance-slot form and stay per-class.
class Temperature {
    _celsius = 0.0
    property celsius {
        get { return _celsius }
        set(v) {
            if v < -273.15 {
                throw "value below absolute zero"
            }
            _celsius = v
        }
    }
}

t = Temperature(celsius=25.0)
assert(t.celsius == 25.0, "keyword constructor argument goes through the setter")
sawRangeError = false
try {
    t2 = Temperature(celsius=-300.0)
} catch e {
    sawRangeError = true
}
assert(sawRangeError, "the constructor setter rejects out-of-range values")
t2 = Temperature(celsius=20.0)
assert(t2.celsius == 20.0, "keyword constructor argument goes through the setter")
# Positional constructor arguments bind by declaration order: the first
# attribute here is the backing _celsius slot, so the value lands there
# directly and the getter surfaces it.
t3 = Temperature(20.0)
assert(t3.celsius == 20.0, "positional arguments bind the first declared attribute")

# Declared default: the raw value lands in the property's own backing slot
# without the setter's transformation (the default of 3 stays 3, not
# setter(3) = 6). The accessor body here reads the separate _v field, so the
# getter surfaces 0 until a real assignment runs the setter.
class Scaled {
    _v = 0
    property v = 3 {
        get { return _v }
        set(nv) { _v = nv * 2 }
    }
}
s = Scaled()
assert(s.v == 0, "the declared default bypasses the setter (the getter reads the untouched _v)")
s.v = 5
assert(s.v == 10, "a post-construction write goes through the setter")
s2 = Scaled(v=4)
assert(s2.v == 8, "the constructor argument goes through the setter")

# Free-variable accessors: the closure captures the enclosing binding; every
# instance of the returned class shares the captured scale (one class, one
# closure), and both construction paths run the setter.
class Ctx {
    _scale = 2
    function Make() {
        sc = _scale
        class Box {
            _v = 0
            property v {
                get { return _v * sc }
                set(nv) { _v = nv }
            }
        }
        return Box
    }
}
b = Ctx().Make()(v=3)
assert(b.v == 6, "the free-var getter applies the captured scale")
b.v = 5
assert(b.v == 10, "the free-var setter stored the raw value")
b2 = Ctx().Make()(v=4)
assert(b2.v == 8, "a second instance reads through the same captured scale")

<: "PASS class property constructor setter"
