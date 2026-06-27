#!al
# Test: os.system coroutine yielding — other coroutine should progress during system()

import os

function systemWorker() {
    code = os.system("true")
    return code
}

function counter() {
    i = 0
    while i < 5000 { i = i + 1 }
    return i
}

# Coroutine test: system yields, counter should progress
c1 = co systemWorker()
c2 = co counter()
# system("true") returns 0 on success
assert(c1.result == 0)
assert(c2.result == 5000)

# Non-coroutine backward compat — synchronous system still works
r = os.system("true")
assert(r == 0)

<: "os system coroutine tests passed\n"
