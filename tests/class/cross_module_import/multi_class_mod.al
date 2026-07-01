# Module with multiple classes for cross-module import testing

class ClassA {
    val = 0
    method Set(v) {
        val = v
    }
    method Get() {
        return val
    }
}

class ClassB {
    name = ""
    method Set(n) {
        name = n
    }
    method Get() {
        return name
    }
}

class ClassC {
    total = 0
    method Add(v) {
        total = total + v
    }
    method Sum() {
        return total
    }
}
