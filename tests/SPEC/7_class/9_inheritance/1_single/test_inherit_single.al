#!al
# SPEC 7.9.1: single inheritance - class B(A); attribute initializers are
# inherited regardless of their form (scalar literal, void, list, dict).
class A { x = 1 }
class B(A) { y = 2 }
b = B()
assert(b.x == 1 && b.y == 2)

class Container {
    items = []
    mapping = {}
    payload = void
    n = 100
}
class ChildContainer(Container) {}
c = ChildContainer()
assert(len(c.items) == 0, "list initializer inherits")
assert(len(c.mapping) == 0, "dict initializer inherits")
assert(c.payload == void, "void initializer inherits")
assert(c.n == 100, "scalar initializer inherits")

class Override(Container) {
    items = [9]
}
o = Override()
assert(len(o.items) == 1 && o.items[0] == 9, "child override wins")
assert(o.n == 100, "sibling attrs keep parent defaults")
<: "PASS: §7.9.1 single inheritance\n"
