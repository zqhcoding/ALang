#!al
# Test: fs.open + file.read synchronous in coroutine context
# File object methods (read/write/close/readLine) remain synchronous
# because FILE* handles are thread-local in glibc.

import fs
import sys
import os

FS_TMP = void

if sys.platform == "windows" {
    FS_TMP = os.getEnv("TEMP") + "/"
} else {
    FS_TMP = "/tmp/"
}

# Write a test file first
fs.writeFile(FS_TMP + "co_test_open.txt", "hello_file_sync")

function OpenReadWorker() {
    f = fs.open(FS_TMP + "co_test_open.txt", "r")
    content = f.read()
    f.close()
    return content
}

# In coroutine context, file.open/read/close are synchronous
# (but readFile/writeFile/copy are async)
c1 = co OpenReadWorker()
assert(c1.result == "hello_file_sync")

# Non-coroutine backward compat
f = fs.open(FS_TMP + "co_test_open.txt", "r")
content = f.read()
f.close()
assert(content == "hello_file_sync")

<: "fs open/read tests passed\n"
