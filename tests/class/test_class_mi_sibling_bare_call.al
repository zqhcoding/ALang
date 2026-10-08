# Test: bare call to a method inherited through a SIBLING branch under
# multiple inheritance
#
# Bug: inside a class method, a bare method call (implicit this., spec 7.5.7
# priority 4) resolves only against the ENCLOSING class's own ancestor chain.
# When the enclosing class is used as one parent of a multiple-inheritance
# subclass, methods that reach the instance only through a sibling parent
# are invisible to the bare call and the compiler falls through to module
# symbols, raising NameError at runtime. The explicit form this.Invalidate()
# dispatches dynamically on the instance and works, which contradicts the
# spec's claim that `Add(x)` is equivalent to `this.Add(x)`.
#
# Observed: NameError: undefined module symbol 'Invalidate'
# Expected: "invalidated" (the runtime instance has the method)

class WidgetBase {
    function Invalidate() { return "invalidated" }
}

class Mixin {
    function ScrollTo() {
        return Invalidate()
    }
    function ScrollToThis() {
        return this.Invalidate()
    }
}

class Thing(Mixin, WidgetBase) {
}

th = Thing()

r1 = th.ScrollToThis()
assert(r1 == "invalidated", "explicit this. sibling call should work, got " + str(r1))

r2 = th.ScrollTo()
assert(r2 == "invalidated", "bare sibling call should equal this. call, got " + str(r2))

<: "PASS: bare call to sibling-branch inherited method"
