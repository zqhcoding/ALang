#!al
# Stage 3 parser: class body parse shapes — attributes, methods, single
# inheritance `class Child(Parent)` (SPEC §7.9.1), method override, and
# multi-line method bodies. Semantics live in tests/class/; here we pin
# that the grammar accepts the shapes and binds this/super correctly.

class Shape {
  name = "shape"

  function Describe() {
    return "a " + this.name
  }
}

class Circle(Shape) {
  name = "circle"
  radius = 1

  function Area() {
    return 3 * this.radius * this.radius
  }

  function Describe() {
    return "a " + this.name + " with area " + str(this.Area())
  }
}

c = Circle()
assert(c.name == "circle")
assert(c.Area() == 3)
assert(c.Describe() == "a circle with area 3")

p = Shape()
assert(p.Describe() == "a shape")

# multi-line method body across lines
class Multi {
  function Sum(a,
               b) {
    return a +
      b
  }
}
m = Multi()
assert(m.Sum(2, 3) == 5)

<: "class parse shapes PASS"
