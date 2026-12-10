#!al
# GC __finalize: file objects hold native FsContext (FILE*) resources that are
# freed by __finalize (FsFileFinalize) when the GC sweeps the object. Open many
# file handles without explicitly closing, force sweeps via a low allocation
# threshold, then open a large batch at the end — if FsContext leaks (finalize
# never runs), the file descriptor limit is exhausted and fs.open returns void.

import fs
import sys
import os

FS_TMP = void

if sys.platform == "windows" {
    FS_TMP = os.getEnv("TEMP") + "/"
} else {
    FS_TMP = "/tmp/"
}

# Write a source file once
fs.writeFile(FS_TMP + "mem_fs_finalize.txt", "payload_for_finalize_test")

# Repeatedly open and DROP the file object (no explicit close); only GC
# __finalize can free the FsContext/FILE*. Iteration counts are high enough
# that RSS reaches its steady state within the sampled window; a real
# FsContext/FILE* leak would keep growing forever (and exhaust the fd limit).
i = 0
while i < 100000 {
    f = fs.open(FS_TMP + "mem_fs_finalize.txt", "r")
    # f dropped here — __finalize must release the FILE* on sweep
    i = i + 1
}

# Now open a large batch. If handles leaked, this hits the fd limit and
# fs.open returns void, failing the assert.
j = 0
openCount = 0
while j < 100000 {
    f = fs.open(FS_TMP + "mem_fs_finalize.txt", "r")
    if type(f) != type(void) {
        openCount = openCount + 1
    }
    f.close()
    j = j + 1
}
assert(openCount == 100000)

<: "done\n"