#!al
# Test: fs.readFile coroutine yielding — other coroutine should progress during I/O

import fs

# Write a test file first (synchronous)
fs.writeFile("/tmp/co_test_read.txt", "hello_coroutine_read")

function readWorker() {
    content = fs.readFile("/tmp/co_test_read.txt")
    return content
}

function counter() {
    i = 0
    while i < 5000 { i = i + 1 }
    return i
}

# Coroutine test: readFile yields, counter should progress
c1 = co readWorker()
c2 = co counter()
assert(c1.result == "hello_coroutine_read")
assert(c2.result == 5000)

# Non-coroutine backward compat — synchronous readFile still works
r = fs.readFile("/tmp/co_test_read.txt")
assert(r == "hello_coroutine_read")

<: "fs readFile coroutine tests passed\n"
