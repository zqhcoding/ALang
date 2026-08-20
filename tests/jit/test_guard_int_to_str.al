#!al
# JIT guard regression: loop-local variable type mutation int -> str.
# v is recorded as int 0 by the trace; the `if i == 1500` flip assigns a
# string, so the GUARD_TYPE on v (and the int->str coercion of acc) must
# side-exit the trace back to the interpreter.
#
# Interpreter (--jit=disable): at i==1500 v="hello", acc = 0 + "hello" coerces
# to str "0hello", then appends "hello" each iteration -> str of length
# 1 + 5*1500 = 7501.
# Under default JIT this must pass:
# the trace keeps v as int 0, acc stays int 0 (same root cause as the GUARD_CMP defect:
# the single-if body is permanently skipped after trace recording).
# Tracked: reviews/issues/issue_7_jit_guard_cmp_no_sideexit_20260819.md

n = 3000 : int
v = 0 : int
acc = 0
i = 0 : int
while i < n {
    if i == 1500 {
        v = "hello"
    }
    acc = acc + v
    i = i + 1
}
# Interpreter: acc == "0" + "hello" * 1500
assert(type(acc).name == "str")
assert(acc.len == 1 + 5 * 1500)
<: type(acc).name
<: acc.len