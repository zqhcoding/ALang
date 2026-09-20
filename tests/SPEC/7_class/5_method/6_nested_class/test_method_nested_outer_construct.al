#!al
# Nested-class methods constructing the enclosing class (spec 7.5.6, 7.5.7
# priority #2, 7.2.2/7.2.3 initializers).
#
# While the outer class body compiles, its attribute table is already
# complete when nested classes compile, so a nested-class method can build
# populated instances of the enclosing class with sequential, partial and
# named initializers. Named initialization of a class that contains nested
# classes also binds attributes correctly (nested-class slots sit after the
# attributes in the class symbol pool).

class Outer {
    x = 0
    y = 0

    class Helper {
        function Make(v) {
            return Outer(v, 2)
        }

        function MakePartial(v) {
            return Outer(v)
        }

        function MakeNamed(v) {
            return Outer(x=v, y=3)
        }
    }

    function GetHelper() {
        return Helper()
    }
}

h = Outer().GetHelper()
a = h.Make(1)
assert(a.x == 1 && a.y == 2)

b = h.MakePartial(5)
assert(b.x == 5 && b.y == 0)

c = h.MakeNamed(7)
assert(c.x == 7 && c.y == 3)

# Named init at module level on a class that contains nested classes.
d = Outer(y=6)
assert(d.x == 0 && d.y == 6)

<: "PASS: nested-class methods construct the enclosing class\n"
