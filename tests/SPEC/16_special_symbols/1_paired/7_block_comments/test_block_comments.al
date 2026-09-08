#!al
# Test: block comment paired symbols (§16.1.7, §16.1.8, §16.1.9)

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
