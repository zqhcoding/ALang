#!al
# JIT/interpreter equivalence for comparisons and short-circuit operators in
# hot loops (comparison rules, 4.5 short-circuit): int/float
# promotion inside the recorded compare, cross-type equality silence,
# the &&-composed range check, and && / || return-value contract.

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
                if 0 < i && i < 10 {
                    hits = hits + 2
                }
            }
        }
        i += 1
    }
    return hits
}

r = CmpLoop(2000)
# the range check composes with &&: true for i in 1..9 (+2 each);
# 1 != "1" adds 1 per iteration. Total = 2000 + 18.
assert(r == 2018, "CmpLoop interpreter contract, got " + str(r))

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
