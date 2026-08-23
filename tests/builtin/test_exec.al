# Test exec() builtin - SPEC 18.6
# exec(code[, globals, locals]) -> void: same as eval but no return value

# exec with simple statement (no return)
r1 = exec("x = 10")
# exec returns void (no value)
assert(r1 == void)

# exec with multiple statements
r2 = exec("y = 5\nz = 10")
assert(r2 == void)

# exec with function definition
r3 = exec("function Foo() { return 42 }")
assert(r3 == void)

# exec with if statement
r4 = exec("if true { a = 1 } else { a = 2 }")
assert(r4 == void)

# exec with globals dict
g = {"existing": 100}
r5 = exec("existing = 200", g)
assert(r5 == void)

# exec with globals and locals dicts
g2 = {"g_var": 10}
l2 = {"l_var": 20}
r6 = exec("g_var = 100", g2, l2)
assert(r6 == void)

# exec with void globals
r7 = exec("x = 5", void)
assert(r7 == void)

# exec with void globals and void locals
r8 = exec("x = 5", void, void)
assert(r8 == void)

# Compile error throws RuntimeError
try {
    exec("syntax error here !!!")
    assert(false, "exec with syntax error should throw")
} catch e {
    assert(true)
}

# Type mismatch: non-string code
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

# No args throws
try {
    exec()
    assert(false, "exec() should throw")
} catch e {
    assert(true)
}

# Non-dict globals throws
try {
    exec("x = 5", "not a dict")
    assert(false, "exec with non-dict globals should throw")
} catch e {
    assert(true)
}

print("test_exec: PASS")
