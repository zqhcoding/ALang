#!al
# Guard: the declare-only const form is a compile error. A const binding can
# never be written after its declaration, so a declaration without an
# initializer could never receive a value.
const x : int
<: "unreachable"
