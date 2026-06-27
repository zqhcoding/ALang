#!al
# Test: os.popen coroutine yielding — other coroutine should progress during popen

import os

function popenWorker() {
    result = os.popen("echo hello_coro", "r")
    return result
}

function counter() {
    i = 0
    while i < 5000 { i = i + 1 }
    return i
}

# Coroutine test: popen yields, counter should progress
c1 = co popenWorker()
c2 = co counter()
result = c1.result
assert(result == "hello_coro\n")
assert(c2.result == 5000)

# Non-coroutine backward compat — synchronous popen still works
r = os.popen("echo sync_test", "r")
assert(r == "sync_test\n")

<: "os popen coroutine tests passed\n"
