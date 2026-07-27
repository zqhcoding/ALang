#!al
# Test: time.sleep coroutine yielding — other coroutine should progress during sleep

import time

function Sleeper() {
    time.sleep(0.1)
    return "woke"
}

function Counter() {
    i = 0
    while i < 1000 { i = i + 1 }
    return i
}

# Coroutine test: sleep yields, counter should progress
c1 = co Sleeper()
c2 = co Counter()
assert(c1.result == "woke")
assert(c2.result == 1000)

# Non-coroutine backward compat — synchronous sleep still works
start = time.time()
time.sleep(0.05)
elapsed = time.time() - start
assert(elapsed >= 0.04)

<: "time sleep coroutine tests passed\n"
