#!al
# Regression guard: set[T] element validation is missing.
# InferTypeFromExpr handles ExprType_Set with kind=Set only — no element
# type inference (compiler.cc:530-532), so InferredType.params stays empty
# and matches() short-circuits to true ("Empty inferred list matches any
# list annotation" logic). A str element passes a set[int] annotation.
#
# Desired: compile error ("type mismatch for variable").
s : set[int] = {"a"}
<: "unreachable"
