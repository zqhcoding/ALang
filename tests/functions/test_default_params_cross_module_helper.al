# Helper for test_default_params_cross_module.al
# Contains functions with default params for cross-module testing.

function Foo(a, b = 0) {
    return b
}

function Greet(name = "World") {
    return "Hello, " + name + "!"
}

function WithFloat(x, y = 0.5) {
    return x + y
}

function WithBool(active = false) {
    return active
}

function MultiDefaults(a = 1, b = 2, c = 3, d = 4) {
    return a + b + c + d
}

function RequiredDefault(a, b = 10, c = 20) {
    return a + b + c
}
