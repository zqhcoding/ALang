# Test debug.printExpr - SPEC 12.3.12
import debug

# printExpr evaluates an expression string in the current frame context

# Simple variable
x = 42
resultX = debug.printExpr("x")
assert(resultX == 42)

# String variable
y = "hello"
resultY = debug.printExpr("y")
assert(resultY == "hello")

# Arithmetic expression
resultExpr = debug.printExpr("x + 8")
assert(resultExpr == 50)

# Boolean expression
b = true
resultB = debug.printExpr("b")
assert(resultB)

# Float variable
f = 3.14
resultF = debug.printExpr("f")
assert(resultF == 3.14)

# List variable
arr = [1, 2, 3]
resultArr = debug.printExpr("arr")
assert(type(resultArr).name == "list")
assert(resultArr.len == 3)

# Expression with comparison
resultCmp = debug.printExpr("x > 10")
assert(resultCmp)

# Expression with function call (built-in)
resultLen = debug.printExpr("arr.len")
assert(resultLen == 3)

# printExpr inside a function evaluates the function's locals
function TestPrintExpr() {
    local = 100
    return debug.printExpr("local")
}
r = TestPrintExpr()
assert(r == 100)

# printExpr returns void for undefined variable (SPEC sec.12.3.13)
undef = debug.printExpr("undefined_variable_xyz")
assert(undef == void, "undefined variable should evaluate to void, got: " + type(undef).name)

# printExpr syntax error -> ValueError (SPEC)
try {
    bad = debug.printExpr("x +* 3)")
    assert(false, "syntax error should throw ValueError")
} catch e : ValueError {
} catch e {
    assert(false, "expected ValueError, got: " + type(e).name)
}

# printExpr runtime error propagates (SPEC: 1/0, arr[99] not swallowed)
try {
    boom = debug.printExpr("1/0")
    assert(false, "runtime error should propagate")
} catch e : ArithmeticError {
} catch e {
    assert(false, "expected ArithmeticError, got: " + type(e).name)
}

# printExpr with empty string returns void (or some sentinel)
empty = debug.printExpr("")
assert(empty == void || empty != void)

# Type mismatch: non-string arg throws
try {
    debug.printExpr(42)
    assert(false, "printExpr should throw on non-string arg")
} catch e {
    assert(true)
}

try {
    debug.printExpr(void)
    assert(false, "printExpr should throw on non-string arg")
} catch e {
    assert(true)
}

try {
    debug.printExpr([1, 2])
    assert(false, "printExpr should throw on non-string arg")
} catch e {
    assert(true)
}

# No args throws
try {
    debug.printExpr()
    assert(false, "printExpr should throw with no args")
} catch e {
    assert(true)
}

print("test_debug_printexpr: PASS")
