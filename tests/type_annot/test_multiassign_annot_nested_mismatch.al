#!al
# Regression guard: nested annotations on multi-assign targets must
# constrain inner element types, same as the plain-declaration path
# (x : list[list[int]] = [["s"]] errors; the unpacking form must too).
x : list[list[int]], b : str = [["s"], "x"]
<: "unreachable"
