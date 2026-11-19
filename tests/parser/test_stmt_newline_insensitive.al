#!al
# Parser: statements and expressions are newline-insensitive
# (whitespace has no grammar role -- whitespace has no grammar role. Two assignments fit on one
# line, and a binary operator continues the expression from either the line
# END or the line START.

# two statements on one line
x = 1 y = 2
assert(x == 1 && y == 2)

# operator at line END continues the expression
a = 1 +
2
assert(a == 3)

# operator at line START also continues it
b = 1
+2
assert(b == 3)

# blank/indented lines do not terminate anything
c = 10 *
      3
assert(c == 30)

<: "newline insensitive PASS"
