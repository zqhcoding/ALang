# Benchmark: OOP - class instantiation
class Point {
    x = 0
    y = 0
    function Init(x, y) {
        this.x = x
        this.y = y
    }
    function GetX() {
        return this.x
    }
    function GetY() {
        return this.y
    }
}

function bench_class_instantiate() {
    n = 1000000 : int
    sum = 0 : int
    i = 0 : int
    while i < n {
        p = Point()
        p.Init(i, i + 1)
        sum = sum + p.GetX() + p.GetY()
        i = i + 1
    }
    <: sum
}
bench_class_instantiate()
