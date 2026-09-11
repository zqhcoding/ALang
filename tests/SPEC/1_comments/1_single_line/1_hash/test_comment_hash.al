#!al

# §1.1.1: # hash single-line comments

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

# A comment before ANY statement kind: every statement must start at a
# real token (comments are statement-boundary transparent).
# Comment before bare type-decl
z : int
z = 5
assert(z == 5)
<: "PASS: comment before bare type-decl\n"

# Comment before return / if / while / function / class
function Outer() {
  w = 1
  # comment inside a function body
  # comment line
  return w
}
assert(Outer() == 1)
<: "PASS: comment before return\n"

ifv : int
# comment before if
if true {
  ifv = 11
}
assert(ifv == 11)
<: "PASS: comment before if\n"

# comment before while
n = 0
# comment line
while n < 3 {
  n = n + 1
}
assert(n == 3)
<: "PASS: comment before while\n"

# comment before function
# comment line
function Twice(v) {
  return v * 2
}
assert(Twice(4) == 8)
<: "PASS: comment before function\n"

# comment before class
# comment line
class Pt {
  x = 0
  y = 0
}
p = Pt()
p.x = 2
p.y = 3
assert(p.x == 2 && p.y == 3)
<: "PASS: comment before class\n"
<: "PASS: §1.1.1 hash comments\n"
