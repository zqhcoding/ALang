#!al
# Test: fs.copy coroutine yielding — other coroutine should progress during I/O

import fs

# Write a source file first
fs.writeFile("/tmp/co_test_copy_src.txt", "hello_copy_content")

function copyWorker() {
    result = fs.copy("/tmp/co_test_copy_src.txt", "/tmp/co_test_copy_dst.txt")
    return result
}

function counter() {
    i = 0
    while i < 5000 { i = i + 1 }
    return i
}

# Coroutine test: copy yields, counter should progress
c1 = co copyWorker()
c2 = co counter()
assert(c1.result == true)
assert(c2.result == 5000)

# Verify copy was successful
content = fs.readFile("/tmp/co_test_copy_dst.txt")
assert(content == "hello_copy_content")

<: "fs copy coroutine tests passed\n"
