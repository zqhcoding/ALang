#!al
# Guard: inside a method of a class, the private members (leading
# underscore) of another instance of the same class are reachable. The rule
# follows the class chain: an instance is open to the methods of every class
# on its own chain. A base-class method may therefore touch a subclass
# instance, while a subclass method may not touch a base-class instance. A
# function outside any class never reaches an instance (compile-time
# rejection, see test_class_private_plain_function_reject.al).
class Counter {
    _count = 0

    method Set(n) {
        _count = n
    }

    method Get() {
        return _count
    }

    method _step(n) {
        return n + 1
    }

    method Twin() {
        c = Counter()
        c.Set(_step(_count))
        return c
    }

    # An annotated parameter of the method's own class.
    method Sync(other : Counter) {
        other._count = _step(other._count)
        return other._count
    }

    method CallPrivateOn(other : Counter) {
        return other._step(10)
    }

    # An unannotated receiver: the runtime check decides.
    method ReadUntyped(other) {
        return other._count + 1
    }

    # A hot loop over a private member of another instance: the JIT compiles
    # the loop and must keep the interpreter's result.
    method HotAdd(other : Counter, times) {
        i = 0
        while i < times {
            other._count = other._count + 1
            i = i + 1
        }
        return other._count
    }
}

class BigCounter(Counter) {
    # An unannotated receiver: the runtime check decides, and the base class
    # is not on the method's own chain from the subclass's point of view.
    method ReadBaseInstance(base) {
        return base._count
    }
}

a = Counter()
a.Set(1)
b = Counter()
b.Set(10)

# Reading, assigning and calling through an annotated parameter.
assert(a.Sync(b) == 11, "same-class private assignment through an annotated parameter")
assert(b.Get() == 11, "the assignment reached the other instance")
assert(a.CallPrivateOn(b) == 11, "same-class private method call")

# An instance built inside a method is read through another instance.
t = a.Twin()
assert(t.Get() == 2, "private access on a freshly built same-class instance")

# An unannotated receiver goes through the runtime check.
assert(a.ReadUntyped(b) == 12, "same-class private access through an unannotated receiver")

# A base-class method reaches a subclass instance.
big = BigCounter()
big.Set(5)
assert(a.Sync(big) == 6, "a base-class method reaches a subclass instance")
assert(big.Get() == 6, "the subclass instance was updated")

# A subclass method does not reach a base-class instance.
denied = false
try {
    big.ReadBaseInstance(a)
} catch e : AttributeError {
    denied = true
}
assert(denied, "a subclass method must not read a private member of a base-class instance")

# The hot loop, interpreted at first and compiled afterwards.
hot = Counter()
assert(a.HotAdd(hot, 3000) == 3000, "hot loop over a private member of a same-class instance")
assert(hot.Get() == 3000, "hot loop wrote every increment")

<: "PASS same-class private access"
