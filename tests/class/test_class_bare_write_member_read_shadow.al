# Test: bare attribute write silently becomes a local after a member read
# of the same name in the method
#
# Bug: inside a class method, if the name X appears anywhere as a member
# read (`recv.X`, including the write's own right-hand side, which evaluates
# before the assignment), a later bare write `X = ...` no longer writes the
# attribute: it silently creates a method-local instead. The attribute keeps
# its old value and no error is reported. The spec 6.7 local-inference
# ("outer name read earlier in this scope") appears to count member reads of
# the same name, and the spec 7.5.7 attribute-write equivalence
# (`value = x` writes the attribute) does not hold in this shape. A bare
# read of X before the write does NOT trigger it; only member reads do.
#
# Observed: a.fm stays void, Run() returns the value only through the local
# Expected: a.fm == "from-host" (bare attribute write)

class H {
    fm = "from-host"
}

class A {
    fm = void
    host = void

    function Setup() {
        host = H()
        return void
    }

    function Run() {
        t = host.fm
        fm = t
        return fm
    }
}

a = A()
a.Setup()
r = a.Run()

assert(r == "from-host", "Run should return the host value, got " + str(r))
assert(a.fm == "from-host", "bare write should update the attribute, got " + str(a.fm))

<: "PASS: bare attribute write after member read of the same name"
