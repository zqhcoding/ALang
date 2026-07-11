# Helper for test_default_params_cross_module.al
# Contains functions with default params for cross-module testing.

function Foo(a, b = 0) {
    return b
}

function Greet(name = "World") {
    return "Hello, " + name + "!"
}
