# Accessor direction matrix: getter-only, setter-only and both-way
# properties, plus the error shapes for the missing direction. A missing
# direction must raise a positioned error and must never fall back to a
# dynamic attribute (issue: class property accessors).

function ExpectError(fn, needle) {
    try {
        fn()
    } catch e : str {
        if e.contains(needle) {
            return
        }
        assert(false, "unexpected error: " + e)
    } catch e {
        # Runtime-raised errors (AttributeError and friends) surface as
        # exception objects carrying .message.
        msg = e.message
        if msg.contains(needle) {
            return
        }
        assert(false, "unexpected error: " + msg)
    }
    assert(false, "expected an error containing: " + needle)
}

# both directions
class Temperature {
    property celsius {
        get { return celsius }
        set(v) {
            if v < -273.15 {
                throw "value below absolute zero"
            }
            celsius = v
        }
    }
}

t = Temperature()
assert(t.celsius == void)
t.celsius = 25.0
assert(t.celsius == 25.0)
ExpectError(function() { t.celsius = -999 }, "value below absolute zero")
assert(t.celsius == 25.0)

# getter-only: writes are rejected, no dynamic attribute is created
class ReadOnly {
    property tag { get { return "ro" } }
}
ro = ReadOnly()
assert(ro.tag == "ro")
ExpectError(function() { ro.tag = 5 }, "read-only")
assert(ro.tag == "ro")
assert(!hasattr(ro, "tagx"))

# setter-only: reads are rejected
class WriteOnly {
    property secret {
        set(v) { secret = v }
    }
}
wo = WriteOnly()
wo.secret = "hidden"
ExpectError(function() { return wo.secret }, "write-only")

# initializer seeds the backing slot (readable before any write)
class Seeded {
    property level = 3 {
        get { return level }
        set(v) { level = v }
    }
}
s = Seeded()
assert(s.level == 3)
s.level = 8
assert(s.level == 8)

# constructor keyword binding writes the backing slot directly (documented
# deviation: construction is pre-validation initialization)
class CtorBound {
    property size = 0 {
        get { return size }
        set(v) { size = v }
    }
}
cb = CtorBound(size=9)
assert(cb.size == 9)
cb.size = 10
assert(cb.size == 10)

<: "accessor directions ok"
