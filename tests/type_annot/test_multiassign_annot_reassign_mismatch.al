a : int
# Regression guard: a stored annotation constrains every assignment —
# multi-assign element stores included. After `a : int`, unpacking a
# str element into `a` must fail like the plain `a = "x"` reassign does.
a, b = ["x", "y"]
<: "unreachable"
