#!al

# §1.1.1: # 注释 — single-line comments

# Comment before code
x = 10  # inline comment
assert(x == 10)
<: "PASS: # inline comment\n"

# Line continuation across comment: a = 90 on line 1,
# then a comment line 2, then `    + 10` on line 3
a = 90
# this is a comment
    + 10
assert(a == 100)
<: "PASS: # line continuation\n"

# Multiple # comments
# Comment line 1
# Comment line 2
y = 42
assert(y == 42)
<: "PASS: multiple # comments\n"
