#!al

# §1.1.2: // double-slash single-line comments

// Single line comment
x = 10  // inline comment
assert(x == 10)
<: "PASS: // inline comment\n"

// Line continuation across comment
a = 90  // trailing comment
    + 10
assert(a == 100)
<: "PASS: // line continuation\n"

// Multiple // comments
// Comment line 1
// Comment line 2
y = 42
assert(y == 42)
<: "PASS: multiple // comments\n"
