#!al
# SPEC 3.8 (stage-4 ruling A): annotation validation does NO numeric
# widening, bidirectionally strict.
#
# The negative half (x : float = 5 / x : int = 5.5 are compile errors)
# cannot be asserted in-process (compile errors are not catchable
# exceptions and the SPEC harness has no .expected support) — it is
# pinned by tests/type_annot/test_no_widening_float.al and
# test_no_widening_int.al (+.expected). Here we pin the positive forms.

x : float = 5.0
assert(x == 5.0)
y : int = 5
assert(y == 5)
z = 5 : int
assert(z == 5)
w = int(5.9)
assert(w == 5)

<: "no widening (positive forms) PASS"
