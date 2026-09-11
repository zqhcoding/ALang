#!al
# Regression guard: multi-assign annotated targets skipped element
# validation entirely — `a : int` silently received the str element
# while the equivalent `a : int = "x"` was a compile error.
#
# Desired: compile error pointing at the offending element.
a : int, b : str = ["x", "y"]
<: "unreachable"
