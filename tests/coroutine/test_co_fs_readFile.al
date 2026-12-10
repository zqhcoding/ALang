#!al
# Test: fs.readFile coroutine yielding — other coroutine should progress during I/O

import fs
import sys
import os

FS_TMP = void

if sys.platform == "windows" {
    FS_TMP = os.getEnv("TEMP") + "/"
} else {
    FS_TMP = "/tmp/"
}

# Write a test file first (synchronous)
fs.writeFile(FS_TMP + "co_test_read.txt", "hello_coroutine_read")

function ReadWorker() {
    content = fs.readFile(FS_TMP + "co_test_read.txt")
    return content
}

function Counter() {
    i = 0
    while i < 1000 { i = i + 1 }
    return i
}

# Coroutine test: readFile yields, counter should progress
c1 = co ReadWorker()
c2 = co Counter()
assert(c1.result == "hello_coroutine_read")
assert(c2.result == 1000)

# Non-coroutine backward compat — synchronous readFile still works
r = fs.readFile(FS_TMP + "co_test_read.txt")
assert(r == "hello_coroutine_read")

<: "fs readFile coroutine tests passed\n"
