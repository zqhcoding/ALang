#!al
# Regression guard: the multi-param POSITIONAL form must cover every
# element — `list[int, str]` against a 3-element literal left the third
# element unchecked (matches() clamped to min(elements, params)).
#
# Desired: compile error ("type mismatch for variable").
x : list[int, str] = [1, "a", 2.5]
<: "unreachable"
