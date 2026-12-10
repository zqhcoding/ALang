# Fused bytecode shapes must not bypass the accessors: the AttrImm fusion
# family rewrites this.attr loads/stores into direct flat-slot forms; for
# accessor names the compiler keeps them on the generic dispatch. This test
# drives the fusable shapes (this.attr read/write in methods, bare-name
# read/write, aug-assign) through a validating setter so any fusion bypass
# surfaces as a missing throw. (issue: class property accessors)

class Guarded {
    n = 0

    property v {
        get { return n }
        set(x) {
            if x < 0 {
                throw "v must be non-negative"
            }
            n = x
        }
    }

    function WriteThisAttr(x) {
        this.v = x
        return void
    }

    function WriteBare(x) {
        v = x
        return void
    }

    function ReadThisAttr() {
        return this.v
    }

    function ReadBare() {
        return v
    }
}

g = Guarded()
g.WriteThisAttr(1)
assert(g.ReadThisAttr() == 1)
g.WriteBare(2)
assert(g.ReadBare() == 2)
assert(g.v == 2)

# augmented assign inside a method (fused read-modify-write shape)
g.v += 5
assert(g.v == 7)

# negative via every fused shape must still hit the setter validation
try {
    g.WriteThisAttr(-1)
    assert(false, "fused this.attr write bypassed the setter")
} catch e : str {
    assert(e.contains("non-negative"))
}
try {
    g.WriteBare(-2)
    assert(false, "fused bare write bypassed the setter")
} catch e : str {
    assert(e.contains("non-negative"))
}
try {
    g.v -= 100
    assert(false, "augmented write bypassed the setter")
} catch e : str {
    assert(e.contains("non-negative"))
}

# nested function inside a method writing the accessor goes through the
# setter too (captured-receiver path)
class Nested {
    property w {
        get { return w }
        set(x) {
            if x > 100 {
                throw "w too large"
            }
            w = x
        }
    }

    function Run(x) {
        self = this
        helper = function(y) { self.w = y }
        helper(x)
        return w
    }
}
nz = Nested()
assert(nz.Run(3) == 3)
try {
    nz.Run(1000)
    assert(false, "nested write bypassed the setter")
} catch e : str {
    assert(e.contains("too large"))
}

<: "accessor fusion ok"
