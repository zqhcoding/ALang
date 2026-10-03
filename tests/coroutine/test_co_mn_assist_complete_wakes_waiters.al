# Regression (parallel runtime): when a worker coroutine's assist loop drove
# its observation target to CORO_DONE, no completion bookkeeping ran - the
# result waiters registered on that target were never woken (their park has
# no timer: they hang forever), the scheduler's ownership reference leaked,
# and an unobserved fault's accounting was skipped. Completing a target
# inside an assist drive must run the same bookkeeping as the worker pop
# path (waiter wake, reference release).
#
# Shape: T is a long compute, so the assisting observer re-slices it
# (pulled off every queue) across many slices to completion inside its own
# drive loop, while a second observer parks on T via MnWaitForResult. The
# parked observer must be woken by T's completion.

function Churny(n) {
    acc = 0
    i = 0
    while i < 4000000 {
        acc = acc + 1
        i = i + 1
    }
    return n
}

function ObserveA(t) {
    return t.result
}

function ObserveB(t) {
    return t.result
}

t = co Churny(7)
a = co ObserveA(t)
b = co ObserveB(t)

# Whichever observer's assist loop wins the pull, the other parks; the
# loser must still observe the result. Both waits are bounded - a lost
# waiter wake shows up as a TimeoutError here.
ra = a.wait(5000)
assert(ra == 7, "observer A saw the result: " + str(ra))
rb = b.wait(5000)
assert(rb == 7, "observer B woken by the assist completion: " + str(rb))

assert(t.state == "done", "target completed")

<: "PASS test_co_mn_assist_complete_wakes_waiters"
