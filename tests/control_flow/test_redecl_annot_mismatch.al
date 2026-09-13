#!al
# Guard: redeclaring an already-annotated variable with a mismatched
# annotation and a non-matching value is rejected at compile time (the value
# must pass the existing annotation first, per the re-annotation rule).
# See reviews/issues/ for the matching entry.

a : int = 1
a : str = "x"
print("unreachable")
