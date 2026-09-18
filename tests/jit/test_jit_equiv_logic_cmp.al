#!al
# JIT/interpreter equivalence for comparisons and short-circuit operators in
# hot loops (SPEC 4.2 comparison rules, 4.5 short-circuit): int/float
# promotion inside the recorded compare, cross-type equality silence,
# the documented chained-comparison form, and && / || return-value contract.

function CmpLoop(iters) {
    hits = 0
    i = 0
    while i < iters {
        if i < iters + 0.5 {
            if i * 1.0 >= 0 {
                if 1 == "1" {
                    hits = hits + 100
                }
                if 1 != "1" {
                    hits = hits + 1
                }
                if 0 < i < 10 {
                    hits = hits + 2
                }
            }
        }
        i += 1
    }
    return hits
}

r = CmpLoop(2000)
# Per SPEC 4.4.7 chained comparison is (0 < i) < 10: for i >= 10 the LHS
# bool true compares false against 10 -> never taken; for i < 10 it is
# true < 10 -> also cross-type false. So the branch never fires and the
# 1 != "1" add is the only contributor.
assert(r == 2000, "CmpLoop interpreter contract, got " + str(r))

function LogicLoop(iters) {
    acc = 0
    i = 0
    while i < iters {
        v = i && 1
        if v == 1 {
            acc = acc + 1
        }
        w = 0 || 2
        if w == 2 {
            acc = acc + 2
        }
        i += 1
    }
    return acc
}

l = LogicLoop(2000)
# i=0 contributes only the || branch (+2); i=1..1999 contribute +1 and +2.
assert(l == 5999, "LogicLoop contract, got " + str(l))

# single-shot agreement (both modes)
assert((1 && 2) == 2)
assert((0 && 2) == false)
assert((5 || 0) == true)
assert((0 || 7) == 7)

<: "jit-equiv-logic-cmp OK"
