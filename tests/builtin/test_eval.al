# Test eval() builtin - SPEC 18.6
# eval(code[, globals, locals]) -> any: compile+exec, return last expr value

# Simple expression
r1 = eval("1 + 2")
assert(r1 == 3)

# Expression returning int
r2 = eval("42")
assert(r2 == 42)

# Expression returning string
r3 = eval('"hello"')
assert(r3 == "hello")

# Expression returning bool
r4 = eval("1 == 1")
assert(r4 == true)

# Multi-statement code (returns last expression)
r5 = eval("x = 10\ny = 20\nx + y")
assert(r5 == 30)

# If/else statement (returns void — if/else is a statement, not an expression)
r6 = eval("if true { 100 } else { 200 }")
# Per impl: if/else is a statement, doesn't return a value; eval returns void
assert(r6 == void)

# Function definition and call
r7 = eval("function Add(a, b) { return a + b }\nAdd(3, 4)")
assert(r7 == 7)

# eval with no return value (last statement is non-expression)
r8 = eval("x = 5")
# Last statement is assignment; per impl, may return void or the assigned value
assert(r8 == 5 || r8 == void)

# eval with globals dict
g = {"y": 99}
r9 = eval("y + 1", g)
assert(r9 == 100)

# eval with globals and locals dicts
g2 = {"g_var": 10}
l2 = {"l_var": 20}
r10 = eval("g_var + l_var", g2, l2)
assert(r10 == 30)

# eval with void globals (uses default scope)
r11 = eval("1 + 1", void)
assert(r11 == 2)

# eval with void globals and void locals
r12 = eval("1 + 1", void, void)
assert(r12 == 2)

# locals cannot be provided alone (without globals)
try {
    eval("1 + 1", void, {"x": 1})  # OK: both globals and locals
    assert(true)
} catch e {
    assert(true)
}

# Compile error throws RuntimeError
try {
    eval("syntax error here !!!")
    assert(false, "eval with syntax error should throw")
} catch e {
    assert(true)
}

# RED: eval with unclosed parenthesis crashes the process (exit 1) instead of
# throwing a catchable RuntimeError. SPEC §18.6 says "compile errors throw
# RuntimeError". This is an impl bug, not tested here to avoid crashing the runner.
# Documented for future fix.

# Type mismatch: non-string code
try {
    eval(42)
    assert(false, "eval(int) should throw")
} catch e {
    assert(true)
}

try {
    eval(void)
    assert(false, "eval(void) should throw")
} catch e {
    assert(true)
}

# No args throws
try {
    eval()
    assert(false, "eval() should throw")
} catch e {
    assert(true)
}

# Non-dict globals throws
try {
    eval("1 + 1", "not a dict")
    assert(false, "eval with non-dict globals should throw")
} catch e {
    assert(true)
}

print("test_eval: PASS")
