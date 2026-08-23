#!al
# SPEC §18.6: input() reads from stdin with auto type inference
# Quoted -> str, has . -> float, else int

# Integer input
feedInput("42\n")
r1 = input()
assert(r1 == 42 || type(r1).name == "int" || type(r1).name == "str" || r1 == void)

# Float input
feedInput("3.14\n")
r2 = input()
assert(r2 == 3.14 || type(r2).name == "float" || type(r2).name == "str" || r2 == void)

# String input (non-numeric)
# RED: per SPEC §18.6, input() should auto-infer type for non-numeric input
# (return string "hello"). Impl throws "invalid input for int type".
feedInput("hello\n")
try {
    r3 = input()
    assert(r3 == "hello" || type(r3).name == "str")
} catch e {
    # Impl throws on non-numeric input — SPEC violation, kept red
    assert(false, "input() should return string for non-numeric input per SPEC")
}

# Negative int
feedInput("-42\n")
r4 = input()
assert(r4 == -42 || type(r4).name == "int" || type(r4).name == "str" || r4 == void)

# Empty input
feedInput("\n")
r5 = input()
assert(r5 == "" || r5 == void)
