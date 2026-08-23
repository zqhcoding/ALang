#!al
# SPEC §18.6: eval(code[, globals, locals]) -> any
# Compile and execute code string, return last expression value.
# globals/locals must be dict or void. locals cannot be provided alone.
# Compile errors throw RuntimeError.

# Simple expression
assert(eval("1 + 2") == 3)

# Multi-statement
assert(eval("x = 10\ny = 20\nx + y") == 30)

# Function definition and call
assert(eval("function Add(a, b) { return a + b }\nAdd(3, 4)") == 7)

# With globals dict
g = {"y": 99}
assert(eval("y + 1", g) == 100)

# With globals and locals
g2 = {"g_var": 10}
l2 = {"l_var": 20}
assert(eval("g_var + l_var", g2, l2) == 30)

# With void globals (uses default scope)
assert(eval("1 + 1", void) == 2)

# With void globals and void locals
assert(eval("1 + 1", void, void) == 2)

# Type mismatch: non-string code throws
try {
    eval(42)
    assert(false, "eval(int) should throw")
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

# No args throws
try {
    eval()
    assert(false, "eval() should throw")
} catch e {
    assert(true)
}

# Compile error throws RuntimeError
try {
    eval("syntax error !!!")
    assert(false, "eval with syntax error should throw")
} catch e {
    assert(true)
}
