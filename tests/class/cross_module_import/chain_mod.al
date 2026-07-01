# Module with chainable class methods

class Builder {
    value = 0
    method Add(x) {
        value = value + x
        return this
    }
    method Mul(x) {
        value = value * x
        return this
    }
    method Get() {
        return value
    }
}
