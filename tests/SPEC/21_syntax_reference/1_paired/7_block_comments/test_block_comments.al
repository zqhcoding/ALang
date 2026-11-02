#!al
# Test: block comment paired symbols (SPEC 21.3.7, SPEC 21.3.8, SPEC 21.3.9)

# C-style block comment /* ... */
x = 5 /* inline comment */ + 3
assert(x == 8)

# Multi-line /* ... */ block comment
/*
   This is a multi-line
   block comment
*/
y = 10
assert(y == 10)

# Triple-single-quote block comment '''...'''
result = 0
'''SKIP
result = 99
'''
assert(result == 0)

# Triple-double-quote block comment """..."""
result2 = 1
"""SKIP
result2 = 42
"""
assert(result2 == 1)

<: "PASS: block comment paired symbols\n"
