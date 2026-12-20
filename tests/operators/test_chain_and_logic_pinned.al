#!al
# Pins for documented/ambiguous operator semantics discovered by the audit.
#
# 1. Chained comparison: a compile error now. The old evaluation ((0 < x) < 10,
#    a bool ordered against the right operand) produced unreliable results and
#    was rejected; the rejection itself is pinned by
#    test_compare_chained_reject.al. Range checks compose with &&.
# 2. && / || return values (bool operands only): the
#    short-circuit path yields a constant bool, the taken path yields the
#    right operand value. Pinned as the current contract.
#
# the && form is the documented range check
assert(0 < 5 && 5 < 10, "the && form is the documented range check")

# short-circuit skips the RHS side effect
calls = 0
function SideFx() {
    extern calls
    calls += 1
    return true
}
r = false && SideFx()
assert(calls == 0, "&& must not evaluate RHS when LHS is falsy")
r = true || SideFx()
assert(calls == 0, "|| must not evaluate RHS when LHS is truthy")

# return-value contract (ambiguity A1): short-circuit -> const bool,
# taken path -> RHS operand value
assert((1 && 2) == 2)
assert((0 && 2) == false)
assert((3 && 0) == 0)
assert((5 || 0) == true)
assert((0 || 7) == 7)
assert(("" && "x") == false)
assert((void || 9) == 9)

# two precedence levels: && binds tighter than || (4.2)
assert((true || false && false) == true)

# && / || precedence vs == and & (existing matrix pins a related case)
assert((1 == 1) && (2 == 2))

<: "chain-logic-pinned OK"
