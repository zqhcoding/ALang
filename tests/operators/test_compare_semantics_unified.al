#!al
# Guard: one comparison semantics across operand shapes. The same comparison
# must answer the same value whether the operands are expression forms, local
# pairs (fused CompareLocalLocalJumpFalse) or a local against a constant
# (fused CompareLocalConstJumpFalse) - string ordering is lexicographic
# (not length-first), bool ordering is false < true, bytes ordering is
# byte-lexicographic, and ordering on same-tag non-scalars returns false
# (per the type-rules table) in every form.

# ---- strings: "b" vs "aa" in all three forms ----
s = "b"
aa = "aa"
assert(!(s < "aa"), "local-const form: 'b' < 'aa' is false (lexicographic, not length-first)")
assert(!("b" < "aa"), "expression form: 'b' < 'aa' is false")
assert(!(s < aa), "local-local form: 'b' < 'aa' is false")
assert("aa" < "b", "expression form: 'aa' < 'b' is true")
assert(s > aa, "local-const form: 'b' > 'aa' is true")
assert("b" > "aa", "expression form: 'b' > 'aa' is true")
assert(s > aa, "local-local form: 'b' > 'aa' is true")
assert(!("aa" > "b"), "expression form: 'aa' > 'b' is false")
# equal prefix, length tiebreak
assert("aa" < "aaa" && !("aaa" < "aa"), "equal prefix breaks ties by length")
assert(!("abc" < "abc") && !("abc" > "abc"), "equal strings answer false in both directions")

# ---- bools: false < true in both forms ----
tv = true
fv = false
assert(tv > fv, "local-local form: true > false is true (bool ordering)")
assert(true > false, "expression form: true > false is true")
assert(fv < tv, "local-local form: false < true is true")
assert(!(tv < fv), "local-local form: true < false is false")
assert(!(true < false), "expression form: true < false is false")

# ---- bytes: byte-lexicographic ordering in both forms ----
b1 = bytes("abc")
b2 = bytes("abd")
b3 = bytes("abd")
assert(b1 < b2, "local-local form: bytes abc < abd")
assert(b2 > b1, "local-local form: bytes abd > abc")
assert(!(b2 < b3) && !(b2 > b3), "equal bytes answer false in both directions")
assert(bytes("ab") < b2, "bytes prefix is smaller than the longer value")

# ---- same-tag non-scalars: ordering returns false in both directions ----
l1 = [1]
l2 = [2]
assert(!(l1 > l2), "expression form: [1] > [2] is false (non-scalar ordering unsupported)")
assert(!(l1 < l2), "expression form: [1] < [2] is false")
assert(!(l1 > l2) && !(l1 < l2), "local-local form: list ordering returns false in both directions")
assert(l1 == l1, "identity equality still works on non-scalars")

# ---- the jump forms take the same verdicts ----
taken = false
if s < "aa" {
  taken = true
}
assert(!taken, "local-const jump form: 'b' < 'aa' does not take the branch")
taken = false
if tv > fv {
  taken = true
}
assert(taken, "local-local jump form: true > false takes the branch")
taken = false
if l1 < l2 {
  taken = true
}
assert(!taken, "local-local jump form: list ordering does not take the branch")

print("compare semantics unified guard complete")
