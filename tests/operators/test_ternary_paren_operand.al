#!al
# Bug repro: a parenthesized ternary as the right operand of a binary
# arithmetic operator miscompiles when the ternary condition is a function
# parameter. The parser/codegen emits a bogus `type(...)` call and the
# arithmetic yields garbage; a plain local variable in the same slot works,
# and the same parenthesized ternary as an assignment RHS works too.
#
# Expected (spec 4.9 ternary + arithmetic):
#   SubParenParam(true)  == 34   # 36 - 2
#   SubParenParam(false) == 33   # 36 - 3
#   SubParenLocal()      == 34   # the local-variable control
#   AddParenParam(true)  == 38   # 36 + 2
#
# Observed:
#   SubParenParam(true)  -> RuntimeError "type() requires exactly 1 argument"
#                           (the expression compiles into a bogus type() call)
#   SubParenParam(false) -> 33 (the false branch happens to work)
#   AddParenParam(true)  -> 37 (garbage; expected 38)
#   SubParenLocal()      -> 34 (the local-variable control is correct)

function SubParenParam(flag) {
    return 36 - (flag ? 2 : 3)
}

function AddParenParam(flag) {
    return 36 + (flag ? 2 : 3)
}

function SubParenLocal() {
    flag = true
    return 36 - (flag ? 2 : 3)
}

r1 = SubParenParam(true)
assert(r1 == 34, %"SubParenParam(true) = {r1} (expected 34)")

r2 = SubParenParam(false)
assert(r2 == 33, %"SubParenParam(false) = {r2} (expected 33)")

r3 = SubParenLocal()
assert(r3 == 34, %"SubParenLocal() = {r3} (expected 34)")

r4 = AddParenParam(true)
assert(r4 == 38, %"AddParenParam(true) = {r4} (expected 38)")

print("ternary paren operand repro OK")
