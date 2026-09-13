#!al
# Positive pins: const/static/inline declaration keywords are silently
# ignored per SPEC (18_other/unimplemented notes) -- they parse, declare the
# variable, and impose no constraint.

const x = 5
x = 6
assert(x == 6, "const imposes no read-only constraint")

static y = 1
y = 2
assert(y == 2, "static imposes no constraint")

inline z = 3
z = 4
assert(z == 4, "inline imposes no constraint")

<: "PASS: modifier keywords ignored"
