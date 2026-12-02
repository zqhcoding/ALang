#!al
# Guard: a local whose recorded type comes from an int load must not be read
# back as an int after a fallback-call store put raw unknown-type bits in the
# frame slot. The type guard for that load used to be emitted once at trace
# entry (prologue) while the load itself re-executed on every compiled
# iteration - when the callee's result flipped to a string, the next reload
# pulled string bits into an int register and the accumulator absorbed
# garbage instead of the interpreter's TypeError.
# The guard now re-checks on every iteration (the local takes a risky store),
# so the flip deopts at the reload and the interpreter handles the string.
class Flipper {
    n = 0
    flipAt = -1
    function Calc(k) {
        n = n + 1
        if n == flipAt {
            return "x"
        }
        return k
    }
}

function work(fp) {
    total = 0
    i = 0
    x = 0
    while i < 6000 {
        total = total + x
        x = fp.Calc(i)
        i += 1
    }
    return total
}

fp = Flipper()
fp.flipAt = 3000
threw = false
try {
    work(fp)
} catch e : TypeError {
    threw = true
}
# Calc increments its counter before checking flipAt, so the 3000th call
# (i == 2999) returns the string, the store commits raw unknown bits, and the
# next iteration's reload deopts; `total + x` raises before Calc is called
# again: 3000 calls total. Without the per-iteration guard the compiled run
# adds the string bits as an int and the loop runs to completion (6000 calls).
assert(threw, "the string iteration must surface the interpreter's TypeError")
assert(fp.n == 3000, %"Calc ran {fp.n} times, want 3000")

# Non-flipping control: the same loop shape stays compiled and correct.
ok = Flipper()
ok.flipAt = -1
r = work(ok)
assert(r == 17991001, %"control total {r}, want 17991001")
assert(ok.n == 6000, %"control ran {ok.n} times, want 6000")

<: "PASS: jit local type-flip guard re-checks per iteration"
