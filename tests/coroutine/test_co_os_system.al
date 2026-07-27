#!al
# Test: os.system coroutine yielding — other coroutine should progress during system()

import os

function SystemWorker() {
    code = os.system("exit 0")
    return code
}

function Counter() {
    i = 0
    while i < 1000 { i = i + 1 }
    return i
}

# Coroutine test: system yields, counter should progress
c1 = co SystemWorker()
c2 = co Counter()
# system("exit 0") returns 0 on success
assert(c1.result == 0)
assert(c2.result == 1000)

# Non-coroutine backward compat — synchronous system still works
r = os.system("exit 0")
assert(r == 0)

<: "os system coroutine tests passed\n"
