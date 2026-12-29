#!al
# Test: os.popen coroutine yielding — other coroutine should progress during popen

import os

function PopenWorker() {
    result = os.popen("echo hello_coro", "r")
    return result
}

function Counter() {
    i = 0
    while i < 1000 { i = i + 1 }
    return i
}

# Coroutine test: popen yields, counter should progress
c1 = co PopenWorker()
c2 = co Counter()
result = c1.result.replace("\r\n", "\n")
assert(result == "hello_coro\n")
assert(c2.result == 1000)

# Non-coroutine backward compat — synchronous popen still works
r = os.popen("echo sync_test", "r").replace("\r\n", "\n")
assert(r == "sync_test\n")

<: "os popen coroutine tests passed\n"
