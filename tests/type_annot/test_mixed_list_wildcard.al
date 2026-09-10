#!al
# Regression guard: a MIXED list infers a wildcard element
# (compiler.cc:514-526), and a wildcard-inferred param matches ANY
# annotation param (matches(), kind==Wildcard -> true). So [1, "a"] passes
# a list[int] annotation — the element check provides zero protection
# exactly when it matters most (heterogeneous data).
#
# Desired: compile error — wildcard INFERENCE only matches a wildcard (*)
# ANNOTATION; list[int] demands int elements.
l : list[int] = [1, "a"]
<: "unreachable"
