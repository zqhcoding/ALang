#!al
# Guard: a class may define __equals(other). When it does, `==` on one of
# its instances calls it and `!=` negates the result; every other class
# keeps comparing instances by identity. The same instance is equal to
# itself without calling the method, the left operand alone decides whether
# the method runs, and the method must answer a bool.
class Point {
    _x = 0
    _y = 0

    function Set(x, y) {
        _x = x
        _y = y
    }

    # Reads the private members of another instance of the same class.
    function __equals(other) {
        return _x == other._x && _y == other._y
    }
}

class Counted {
    calls = 0

    function __equals(other) {
        calls += 1
        return true
    }
}

class Plain {
    _x = 0
}

function Same(a, b) {
    return a == b
}

p = Point()
p.Set(1, 2)
q = Point()
q.Set(1, 2)
r = Point()
r.Set(1, 3)

assert(p == q, "equal values compare equal")
assert(p != r, "different values compare different")
assert(!(p != q), "!= is the negation of ==")
assert(Same(p, q), "the operator form and the function form agree")

# A class without __equals keeps identity comparison.
s = Plain()
t = Plain()
assert(s == s, "an instance equals itself")
assert(s != t, "two instances without __equals never compare equal")

# The same instance is decided without calling the method.
c = Counted()
assert(c == c, "the same instance is equal")
assert(c.calls == 0, "comparing an instance with itself must not call __equals")

# Only the left operand's method runs.
assert(s != c, "a left operand without __equals compares by identity")
assert(c.calls == 0, "the right operand's __equals is not called")
assert(c == s, "the left operand's __equals decides")
assert(c.calls == 1, "__equals ran once")

# A hot loop keeps the result once the JIT has compiled it.
hits = 0
i = 0
while i < 3000 {
    if p == q {
        hits += 1
    }
    if p == r {
        hits += 1000
    }
    i += 1
}
assert(hits == 3000, "hot loop over instance equality, hits=" + str(hits))

# Exceptions from __equals reach the comparison unchanged.
class Failing {
    function __equals(other) {
        throw ValueError("equals failed")
    }
}
f = Failing()
message = ""
try {
    f == Failing()
} catch e : ValueError {
    message = e.message
}
assert(message == "equals failed", "the exception from __equals propagates, got: " + message)

# A non-bool answer is a type error.
class Wrong {
    function __equals(other) {
        return 1
    }
}
typeError = false
try {
    Wrong() == Wrong()
} catch e : TypeError {
    typeError = true
}
assert(typeError, "__equals must return a bool")

# Yielding inside __equals leaves no result behind: also a type error.
class Yielding {
    function __equals(other) {
        yield
        return true
    }
}
typeError = false
try {
    Yielding() == Yielding()
} catch e : TypeError {
    typeError = true
}
assert(typeError, "a yielding __equals cannot answer the comparison")

<: "PASS __equals"
