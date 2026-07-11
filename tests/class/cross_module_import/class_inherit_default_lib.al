class Base {
    function greet(name = "world") {
        return "hello " + name
    }
    function add(x, y = 0) {
        return x + y
    }
}

class Child(Base) {
    function greet(name = "planet") {
        return "hi " + name
    }
    function multiply(x, factor = 1) {
        return x * factor
    }
}
