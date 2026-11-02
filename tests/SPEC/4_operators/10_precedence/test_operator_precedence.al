#!al
# Test: operator precedence (SPEC 4.10)

# Multiplication before addition: 10 + 5 * 2 = 10 + 10 = 20
r1 = 10 + 5 * 2
assert(r1 == 20)

# Bitwise shift before bitwise AND/OR: 1 << 3 | 1 << 1 = 8 | 2 = 10
r2 = 1 << 3 | 1 << 1
assert(r2 == 10)

# Parentheses override: (10 + 5) * 2 = 15 * 2 = 30
r3 = (10 + 5) * 2
assert(r3 == 30)

# Comparison before logical: 0 < x && x < 10
x = 5
r4 = 0 < x && x < 10
assert(r4)

# Unary has highest precedence
r5 = -3 * 4
# -3 * 4 = (-3) * 4 = -12
assert(r5 == -12)

# Ternary is lower than || (spec 15 table, spec 4.9): condition parses as full expr
r6 = 1 || false ? "x" : "y"
assert(r6 == "x")

# Ternary right associativity
r7 = false ? "A" : true ? "B" : "C"
assert(r7 == "B")

<: "PASS: operator precedence — all assertions passed\n"
