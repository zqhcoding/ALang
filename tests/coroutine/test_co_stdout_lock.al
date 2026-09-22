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

# The invariant under test is CONTIGUITY: each coroutine's marker reaches
# stdout as one unbroken byte run. Line ORDER is not part of the invariant -
# both rounds spawn two writers that race for the first worker, so the lines
# may complete in either spawn order. Derive the tag from each line's head
# and require every tag to appear exactly once.
seenTags = []
i = 0
while i < 4 {
    line = lines[i]
    assert(line.len == 90004)
    assert(line.endsWith("_END"))
    tag = line.slice(0, 1)
    assert(tag == "A" || tag == "B" || tag == "C" || tag == "D")
    assert(!seenTags.contains(tag))
    seenTags.append(tag)
    body = line.slice(0, line.len - 4)
    assert(body == tag.repeat(90000))
    i = i + 1
}
assert(seenTags.len == 4)

<: "stdout lock tests passed\n"
