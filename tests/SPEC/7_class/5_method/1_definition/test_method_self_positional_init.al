#!al
# Same-class construction inside member methods (spec 7.5.7 priority #2,
# 7.2.3 sequential/named initialization, 7.4 attribute access).
#
# While a class body is compiling, its member methods can build populated
# instances of their own class: the class name is visible to its methods and
# every attribute (with its default) is collected before any method body
# compiles, so positional, partial, empty and named initializers all work and
# attribute read/write on the fresh instance behaves as anywhere else.

class Point {
    x = 0
    y = 0

    function Add(other) {
        return Point(this.x + other.x, this.y + other.y)
    }

    # Partial sequential init: y falls back to its literal default.
    function ShiftX() {
        return Point(this.x)
    }

    # Empty init: every attribute takes its default value.
    function Origin() {
        return Point()
    }

    # Named init inside the class's own method.
    function OfX(v) {
        return Point(x=v)
    }
}

class TextStyle {
    fg = void

    function Copy() {
        result = TextStyle()
        result.fg = this.fg
        return result
    }
}

# Attribute without a default value provided positionally.
class Tag {
    name

    function Rename(s) {
        return Tag(s)
    }
}

p = Point(1, 2).Add(Point(3, 4))
assert(p.x == 4 && p.y == 6)

s = p.ShiftX()
assert(s.x == 4 && s.y == 0)

o = p.Origin()
assert(o.x == 0 && o.y == 0)

n = p.OfX(9)
assert(n.x == 9 && n.y == 0)

t = TextStyle()
t.fg = "red"
assert(t.Copy().fg == "red")

g = Tag("v1")
assert(g.Rename("v2").name == "v2")

<: "PASS: same-class construction and attribute access inside own methods\n"
