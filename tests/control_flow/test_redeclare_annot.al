#!al
# Positive pins: type-annotated redeclaration semantics.
# - redeclaring with the SAME annotation is allowed
# - annotating a previously plain-assigned variable is allowed (the stored
#   annotation constrains later assignments)
# - redeclaring with a MISMATCHED annotation for an existing annotated var is
#   rejected at compile time (covered by test_redecl_annot_mismatch.expected)

b = 1
b : int = 2
assert(b == 2, "annotating a plain variable rebinds it")

c : int = 1
c : int = 3
assert(c == 3, "same-annotation redeclaration is allowed")

d : str = "x"
d = "y"
assert(d == "y", "annotated variable accepts matching assignment")

# a mismatched later assignment is a compile-time rejection (annotation
# constrains every assignment path); runtime catch is not applicable,
# covered by tests/type_annot/test_annot_reassign_bypass.al

<: "PASS: annotated redeclaration"
