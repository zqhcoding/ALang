#!al
# Regression guard: f-string values bypass annotation
# validation. InferTypeFromExpr returns Unknown for the f-string in assign
# position, and Unknown silently matches any annotation, so an int-annotated
# variable is initialized with a string and type(x) == "str" (exit 0).
#
# Desired: compile error ("type mismatch for variable").
n = 5
x : int = %"v{n}"
<: "unreachable"
