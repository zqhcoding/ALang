#!al
# Regression guard: postfix annotation on an EXISTING
# variable neither validates the value nor protects the type:
# `a = 5` then `a = "s" : int` compiles and a becomes "s" (exit 0).
#
# Desired: compile error ("type mismatch for variable").
a = 5
a = "s" : int
<: "unreachable"
