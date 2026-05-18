# Simple Student Management Example
# Demonstrates: basic class usage, functions
# Use initializer syntax instead of constructor parameters

class Point {
    x = 0
    y = 0

    function display() {
        <: "Point("
        <: this.x
        <: ", "
        <: this.y
        <: ")"
    }

    function get_x() {
        return this.x
    }

    function get_y() {
        return this.y
    }
}

# Test points
p1 = Point(x=3, y=5)
p2 = Point(x=7, y=2)

<: "Point 1: "
p1.display()

<: "Point 2: "
p2.display()

# Calculate sum manually (scope chain limitation prevents creating Point in method)
sum_x = p1.get_x() + p2.get_x()
sum_y = p1.get_y() + p2.get_y()
p3 = Point(x=sum_x, y=sum_y)
<: "Sum: "
p3.display()