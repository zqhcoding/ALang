#!al
# Companion coverage for the parenthesized-ternary-operand miscompile fix.
# The guard test_ternary_paren_operand.al pins the return-position shapes
# (parameter condition, - and +). This file pins the shapes the guard does
# not: expression / global / literal conditions, call-argument contexts,
# augmented assignment inside a loop (fusion-window + ternary-join mix),
# and the join-on-LoadConst fusion that must stay fused and correct.
#
# Spec: 4.9 ternary conditional, 15 operator precedence.

gv = true

# Expression conditions (flag == true) in return position.
function SubParenExpr(flag) {
    return 36 - ((flag == true) ? 2 : 3)
}
r1 = SubParenExpr(true)
assert(r1 == 34, %"SubParenExpr(true) = {r1} (expected 34)")
r2 = SubParenExpr(false)
assert(r2 == 33, %"SubParenExpr(false) = {r2} (expected 33)")

# Global-variable condition.
function SubParenGlobal() {
    return 36 - (gv ? 2 : 3)
}
r3 = SubParenGlobal()
assert(r3 == 34, %"SubParenGlobal() = {r3} (expected 34)")

# Literal condition.
function SubParenLiteral() {
    return 36 - (true ? 2 : 3)
}
r4 = SubParenLiteral()
assert(r4 == 34, %"SubParenLiteral() = {r4} (expected 34)")

# Ternary-with-const result as a call argument (stack-shape corruption
# surfaced here as bogus runtime errors before the fix).
function AddParenCallArg(flag) {
    return 2 + Adjust(flag)
}
function Adjust(flag) {
    return 36 + (flag ? 2 : 3)
}
r5 = AddParenCallArg(true)
assert(r5 == 40, %"AddParenCallArg(true) = {r5} (expected 40)")
r6 = AddParenCallArg(false)
assert(r6 == 41, %"AddParenCallArg(false) = {r6} (expected 41)")

# Augmented assignment across a loop: the ternary join sits right above
# the arithmetic-store fusion windows, exercising the branch-target
# discipline of the local-update fusions too.
function LoopTernarySub(flag) {
    acc = 100
    i = 0
    while i < 4 {
        acc = acc - (flag ? 2 : 3)
        i += 1
    }
    return acc
}
r7 = LoopTernarySub(true)
assert(r7 == 92, %"LoopTernarySub(true) = {r7} (expected 92)")
r8 = LoopTernarySub(false)
assert(r8 == 88, %"LoopTernarySub(false) = {r8} (expected 88)")

# Control: a join that lands ON the const must keep its const fusion
# (the fused form is re-entrant equivalent at the window start).
function TernaryJoinConst(flag) {
    return (flag ? 1.5 : 2) * 3
}
r9 = TernaryJoinConst(true)
assert(r9 == 4.5, %"TernaryJoinConst(true) = {r9} (expected 4.5)")
r10 = TernaryJoinConst(false)
assert(r10 == 6, %"TernaryJoinConst(false) = {r10} (expected 6)")

# Comparisons feeding a ternary inside arithmetic (compare-fusion windows).
function CompareCondArith(a, b) {
    return 10 - ((a < b) ? 1 : 4)
}
r11 = CompareCondArith(1, 2)
assert(r11 == 9, %"CompareCondArith(1,2) = {r11} (expected 9)")
r12 = CompareCondArith(2, 1)
assert(r12 == 6, %"CompareCondArith(2,1) = {r12} (expected 6)")

print("ternary paren operand forms OK")
