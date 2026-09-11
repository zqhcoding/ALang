#!al
# Regression guard: bytes annotations were not wired into the
# variable-annotation path or the type inferencer — `x : bytes = 5` and
# `x : bytes = "s"` silently passed (exit 0, x became an int/str). The
# return path was already wired (GetSlotTypeFromName had SlotBytes).
#
# Desired: compile error ("type mismatch for variable").
x : bytes = 5
<: "unreachable"
