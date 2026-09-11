#!al
# Regression guard: case-variant names inside nested parameterized
# annotations must get the guiding error naming the canonical spelling
# (same convention as flat params), instead of passing silently.
x : list[list[Int]] = []
<: "unreachable"
