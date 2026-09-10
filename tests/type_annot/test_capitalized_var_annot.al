#!al
# Regression guard: capitalized type spellings must be
# rejected with a guiding error. `x : Int = "s"` currently compiles (the
# var-annotation path does not know "Int" at all — silent no-op, the str
# value passes untouched).
#
# Desired: compile error "'Int' is incorrect, use 'int'" (project guiding
# error convention; canonical lowercase spellings + 'string' alias only).
x : Int = "s"
<: "unreachable"
