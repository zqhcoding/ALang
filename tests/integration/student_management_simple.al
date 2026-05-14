# Simple Student Management Example
# Demonstrates: basic class usage, functions

class Point(x, y) {
    function Point(a, b) {
        this.x = a
        this.y = b
    }

    function display() {
        <: "Point("
        <: this.x
        <: ", "
        <: this.y
        <: ")"
    }

    function add(p) {
        return Point(this.x + p.x, this.y + p.y)
    }
}

# Test points
p1 = Point(3, 5)
p2 = Point(7, 2)

<: "Point 1: "
p1.display()

<: "Point 2: "
p2.display()

p3 = p1.add(p2)
<: "Sum: "
p3.display()