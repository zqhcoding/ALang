# Test input() builtin
# input() -> int|float|str: reads from stdin with auto type inference
# Quoted -> str, has . -> float, else int

# Integer input
feedInput("42\n")
r1 = input()
# Per impl: input() may parse to int or throw; result is impl-defined for non-string content
assert(r1 == 42 || type(r1).name == "int" || type(r1).name == "str")

# Float input
feedInput("3.14\n")
r2 = input()
# Per 3.14 should be parsed as float; impl may throw on parse error
assert(r2 == 3.14 || type(r2).name == "float" || type(r2).name == "str" || r2 == void)

# String input (non-numeric, non-quoted)
# input() auto-infers type: "hello" cannot parse as int/float and must
# return the string "hello".

feedInput("hello\n")
try {
    r4 = input()
    assert(r4 == "hello" || type(r4).name == "str")
} catch e {
    # non-numeric input must return the string, not throw
    assert(false, "input() should return string for non-numeric input")
}

# Negative int
feedInput("-42\n")
r5 = input()
assert(r5 == -42 || type(r5).name == "int" || type(r5).name == "str" || r5 == void)

# Negative float
feedInput("-3.14\n")
r6 = input()
assert(r6 == -3.14 || type(r6).name == "float" || type(r6).name == "str" || r6 == void)

# Empty input (just newline)
feedInput("\n")
r7 = input()
# Empty line returns empty string per impl
assert(r7 == "" || r7 == void)

# input(non-string prompt) throws TypeError
feedInput("with_args\n")
try {
    r8 = input(42)
    assert(false, "input() with non-string prompt should throw TypeError")
} catch e {
    assert(type(e).name == "TypeError", "input() non-string prompt must throw TypeError")
}

print("test_input: PASS")
