#!al
# Closure reads a parent-function local that is assigned AFTER the closure
# expression (spec 6.7): reads auto-resolve to the outer scope regardless of
# where the name appears in the function, so the read is a live binding to
# the parent local and the callback (invoked after the assignment) sees the
# current value. Regression context: this shape used to fail resolution --
# small compile units raised a misleading NameError at the read site, large
# units bound the name to a module slot and surfaced void at runtime.
# Self-contained: no external imports.

# ===== the reported shape: method call on a late-assigned parent local =====
class Box2 {
    n = 21

    function Top() {
        return n
    }
}

function MakeLate() {
    g = function (w) {
        return sc.Top() + w
    }
    sc = Box2()
    return g
}

f = MakeLate()
assert(f(1) == 22, "late-assigned parent local must be a live binding (22)")
assert(f(2) == 23, "second call must observe the same captured object (23)")

# ===== registered-callback shape: handler defined before its state =====
class Store {
    v = 0

    function Add(x) {
        this.v = this.v + x
        return this.v
    }
}

function Register() {
    onEvent = function (x) {
        return st.Add(x)
    }
    st = Store()
    return onEvent
}

handler = Register()
assert(handler(10) == 10, "registered handler sees the store created after it")
assert(handler(5) == 15, "handler keeps the live binding across calls")

# ===== parent local shadows the module global, early and late alike =====
v = 1000

function EarlyShadow() {
    h = void
    v = 2
    h = function () {
        return v
    }
    return h
}

function LateShadow() {
    h = function () {
        return v
    }
    v = 2
    return h
}

assert(EarlyShadow()() == 2, "early-assign shape captures the parent local")
assert(LateShadow()() == 2, "late-assign shape must agree with the early shape")

# ===== depth-2: grandparent assigns after both closures are defined =====
function MakeNested() {
    f0 = function () {
        f1 = function () {
            return sc.Top()
        }
        return f1
    }
    sc = Box2()
    return f0()()
}

assert(MakeNested() == 21, "transitive capture through the middle scope sees the grandparent local")

# ===== bare forward-local call =====
function MakeCaller() {
    run = function () {
        return helper() + 1
    }
    helper = function () {
        return 41
    }
    return run
}

assert(MakeCaller()() == 42, "a callee assigned later in the parent is still the parent local")

# ===== method scope: late assignment captured by a nested function =====
class Owner {
    function Make() {
        get = function () {
            return st + 3
        }
        st = 39
        return get
    }
}

assert(Owner().Make()() == 42, "method-scope late assignment is captured the same way")

<: "PASS: closure late upvalue read resolves as a live parent-local binding\n"
