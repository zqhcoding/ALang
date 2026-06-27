#!al
# Test: fs.writeFile coroutine yielding — other coroutine should progress during I/O

import fs

function writeWorker() {
    result = fs.writeFile("/tmp/co_test_write.txt", "hello_coroutine_write")
    return result
}

function counter() {
    i = 0
    while i < 5000 { i = i + 1 }
    return i
}

# Coroutine test: writeFile yields, counter should progress
c1 = co writeWorker()
c2 = co counter()
assert(c1.result == true)
assert(c2.result == 5000)

# Verify file was actually written
content = fs.readFile("/tmp/co_test_write.txt")
assert(content == "hello_coroutine_write")

<: "fs writeFile coroutine tests passed\n"
