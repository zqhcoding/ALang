# Test: coroutine with long loop (more than 100 instructions, tests preemption)
function LongLoop(n) {
    i = 0
    sum = 0
    while i < n {
        sum = sum + i
        i = i + 1
    }
    return sum
}

# 500 iterations — forces multiple preemption slices
c = co LongLoop(500)
<: c.result