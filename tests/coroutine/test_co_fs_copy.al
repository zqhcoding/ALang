#!al
# Test: fs.copy coroutine yielding — other coroutine should progress during I/O

import fs
import sys
import os

# Write a source file first
if sys.platform == "win32" {
    FS_TMP = os.getEnv("TEMP") + "/"
} else {
    FS_TMP = "/tmp/"
}
fs.writeFile(FS_TMP + "co_test_copy_src.txt", "hello_copy_content")

function CopyWorker() {
    result = fs.copy(FS_TMP + "co_test_copy_src.txt", FS_TMP + "co_test_copy_dst.txt")
    return result
}

function Counter() {
    i = 0
    while i < 1000 { i = i + 1 }
    return i
}

# Coroutine test: copy yields, counter should progress
c1 = co CopyWorker()
c2 = co Counter()
assert(c1.result == true)
assert(c2.result == 1000)

# Verify copy was successful
content = fs.readFile(FS_TMP + "co_test_copy_dst.txt")
assert(content == "hello_copy_content")

<: "fs copy coroutine tests passed\n"
