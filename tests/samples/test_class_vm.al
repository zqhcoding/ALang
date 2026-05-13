# Test class functionality in VM

class Point(x, y) {
    function Point(a, b) {
        this.x = a
        this.y = b
    }

    function distance() {
        return this.x * this.x + this.y * this.y
    }
}

# Create object
p = Point(3, 4)
<: "Point created"

# Access attribute
<: "x = "
<: p.x

# Call method
d = p.distance()
<: "distance = "
<: d