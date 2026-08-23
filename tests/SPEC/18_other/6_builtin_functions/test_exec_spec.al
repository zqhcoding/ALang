#!al
# SPEC §18.6: exec(code[, globals, locals]) -> void
# Same as eval but doesn't return a value (side-effects only).

# exec returns void
r = exec("x = 10")
assert(r == void)

# exec with multiple statements
r2 = exec("y = 5\nz = 10")
assert(r2 == void)

# exec with function definition
r3 = exec("function Foo() { return 42 }")
assert(r3 == void)

# exec with globals dict
g = {"existing": 100}
r4 = exec("existing = 200", g)
assert(r4 == void)

# exec with globals and locals
g2 = {"g_var": 10}
l2 = {"l_var": 20}
r5 = exec("g_var = 100", g2, l2)
assert(r5 == void)

# exec with void globals
r6 = exec("x = 5", void)
assert(r6 == void)

# Type mismatch throws
try {
    exec(42)
    assert(false, "exec(int) should throw")
} catch e {
    assert(true)
}

try {
    exec(void)
    assert(false, "exec(void) should throw")
} catch e {
    assert(true)
}

try {
    exec("x = 5", "not a dict")
    assert(false, "exec with non-dict globals should throw")
} catch e {
    assert(true)
}

# No args throws
try {
    exec()
    assert(false, "exec() should throw")
} catch e {
    assert(true)
}

# Compile error throws
try {
    exec("syntax error !!!")
    assert(false, "exec with syntax error should throw")
} catch e {
    assert(true)
}
