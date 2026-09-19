#!al
# Test: cooperative stdout writes are serialized across coroutines.
#
# Spawns test_co_stdout_lock_writer.al and verifies that each coroutine's
# long marker string reached stdout as ONE contiguous byte run. The 400KB
# markers far exceed the pipe buffer, so each marker's single write parks
# mid-string on a full output buffer and resumes after the reader drains.
# With cooperative stdout writes serialized (one in-flight write owner at
# a time), a parked write's remainder can never be separated from its
# prefix by another coroutine's output. That invariant is what terminal
# programs depend on: a write split by an interleaved writer renders its
# second half at whatever cursor position the interloper left behind.

import os
import sys

# Locate the writer helper next to this test file. The child's stdin is
# redirected to the null device: on a never-read stdin the VM's stdin
# watcher can spin the event loop and starve the stdout wakeup
# (environment artifact, unrelated to the serialization under test).
selfPath = sys.argv[0]
sepPos = selfPath.rfind("/")
altPos = selfPath.rfind("\\")
if altPos > sepPos { sepPos = altPos }
dir = "."
if sepPos > 0 { dir = selfPath.slice(0, sepPos) }
writerPath = dir + "/test_co_stdout_lock_writer.al"

# cmd.exe has no /dev/null; NUL is its byte-hole device.
stdinRedirect = " </dev/null"
if sys.platform == "windows" { stdinRedirect = " < NUL" }

out = os.popen(sys.executable + " " + writerPath + stdinRedirect, "r")
lines = out.split("\n")

# Writer emits 4 marker lines + TAIL_OK; split leaves a trailing "" entry.
assert(lines.len == 6)
assert(lines[4] == "TAIL_OK")
assert(lines[5] == "")

runs = [[lines[0], "A"], [lines[1], "B"], [lines[2], "C"], [lines[3], "D"]]
for entry : runs {
    line = entry[0]
    tag = entry[1]
    assert(line.len == 90004)
    assert(line.endsWith("_END"))
    body = line.slice(0, line.len - 4)
    assert(body == tag.repeat(90000))
}

<: "stdout lock tests passed\n"
