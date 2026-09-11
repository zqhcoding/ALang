#!al
# Regression guard: parameterized annotation names were not
# legality-checked — `list[foo]` (unknown name) silently passed with an
# empty literal, because params were pushed unchecked and matches() passes
# unknown base types.
#
# Desired: compile error — the parameter name is not in the supported list
# (int, float, bool, str, string, bytes, list, set, dict, tensor, void).
x : list[foo] = []
<: "unreachable"
