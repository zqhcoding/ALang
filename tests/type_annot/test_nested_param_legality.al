#!al
# Regression guard: nested parameterized annotation params were only
# checked one level deep — `list[list[foo]]` and `list[list[Int]]` passed
# silently because the param loop validated a nested param's base name but
# never descended into the nested annotation's own params.
#
# Desired: compile error — the innermost offending name is reported with
# the guiding message (unknown name → not-supported, case variant →
# canonical-form guide), at any nesting depth.
x : list[list[foo]] = []
<: "unreachable"
