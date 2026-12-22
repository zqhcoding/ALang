#!al
# Guard: a zero-argument fallback method call inside a traced loop must not
# replay the committed loop body. The x86 SysV call frame staged the call's
# raw return slot at [rsp + reserved - 8], which lands on the status dword
# when the call takes no arguments, so the post-call status check read the
# return bits as a failure and side-exited to the loop head; the interpreter
# then re-ran the body - one extra callee invocation and one extra accumulator
# step per exit. The argv buffer now starts at 0x30 on both ABIs, which keeps
# the staged result off the status slot for every argument count.
gF = 1.5

class Flipper {
    n = 0
    flipAt = 0
    function FlipFloat() {
        n = n + 1
        if n == flipAt {
            extern gF
            gF = 7
        }
        return n
    }
}

function workFloat(fp) {
    total = 0.0
    i = 0
    while i < 3000 {
        total = total + gF
        fp.FlipFloat()
        i += 1
    }
    return total
}

# The value flip at a traced-loop iteration: the replay would add 7 once per
# spurious exit and leave fp.n above 3000.
fp = Flipper()
fp.flipAt = 2000
r = workFloat(fp)
assert(r == 10000.0, %"float total {r}, want 10000.0")
assert(fp.n == 3000, %"FlipFloat ran {fp.n} times, want 3000")

# The pure no-flip shape: the status collision alone (no guard exit) must not
# replay either. Before the fix the spurious exits clustered here on x86.
gF = 1.5
fp2 = Flipper()
fp2.flipAt = -1
r2 = workFloat(fp2)
assert(r2 == 4500.0, %"no-flip total {r2}, want 4500.0")
assert(fp2.n == 3000, %"no-flip FlipFloat ran {fp2.n} times, want 3000")

<: "PASS: jit zero-argument fallback call does not replay the loop body"
