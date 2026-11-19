# Fixture module for the attrs-sourced upvalue capture guard. The class
# attribute closures reference the enclosing function's local 'x', which
# makes 'x' a free variable of those closures (auto-upvalue read).
func makeProbe() {
    x = 1

    class Probe {
        get = func() {
            return x
        }
        set = func(v) {
            extern x
            x = v
            return v
        }
    }

    return Probe
}
