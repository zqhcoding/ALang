#!al
# Test: fs.writeFile coroutine yielding -- other coroutine should progress during I/O

import fs
import sys
import os

FS_TMP = void

if sys.platform == "windows" {
    FS_TMP = os.getEnv("TEMP") + "/"
} else {
    FS_TMP = "/tmp/"
}

function WriteWorker() {
    # New SPEC: writeFile returns void, throws on error
    fs.writeFile(FS_TMP + "co_test_write.txt", "hello_coroutine_write")
    return "ok"
}

function Counter() {
    i = 0
    while i < 1000 { i = i + 1 }
    return i
}

# Coroutine test: writeFile yields, counter should progress
c1 = co WriteWorker()
c2 = co Counter()
assert(c1.result == "ok", "writeFile coroutine should complete without throwing")
assert(c2.result == 1000)

# Verify file was actually written
content = fs.readFile(FS_TMP + "co_test_write.txt")
assert(content == "hello_coroutine_write")

<: "fs writeFile coroutine tests passed\n"