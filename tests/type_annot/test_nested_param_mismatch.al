#!al
# Regression guard: nested annotations did not enforce inner element
# types — `list[list[str]]` accepted [["a", 5]] because the annotation
# kept only a flat param name ("list") and dropped the inner params.
#
# Desired: compile error — the mismatch message renders the nested
# annotation and the nested inferred element types fully.
x : list[list[str]] = [["a", 5]]
<: "unreachable"
