a : int
# Regression guard: a stored annotation constrains every assignment —
# multi-assign element stores included. After `a : int`, unpacking a
# str element into `a` must fail like the plain `a = "x"` reassign does.
# (The bare `a : int` decl stays on line 1: a bare type-decl is only
# recognized as the file's first tokens today — separate parser gap.)
a, b = ["x", "y"]
<: "unreachable"
