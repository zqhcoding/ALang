# Module defining a class for cross-module instantiation test.
# The class itself is trivial — the bug is about whether it can
# be instantiated from another module.

class Box {
    value = 0
    method Set(v) {
        value = v
    }
    method Get() {
        return value
    }
}

function NewBox() {
    return Box()
}
