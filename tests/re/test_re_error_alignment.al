#!al
# Guard: regular-expression error handling must be uniform across primitives.
# re.split used to swallow UTF-8 subject errors as "no match" (returning the
# whole subject as one slice) while every other primitive raised RegexError,
# and m.group(2**32) used to answer the whole match after an int64->uint32
# truncation instead of raising. The invalid-UTF-8 subject can only exist as
# a raw stdin read, so the UTF-8 arms run in a self-child fed by a fixture
# file.
import fs
import os
import path
import re
import sys

scratch = path.join(path.dirName(sys.argv[0]), ".tmp_re_align_" + str(os.pid()))
exe = path.join(path.dirName(path.dirName(path.dirName(sys.argv[0]))), "output", "bin",
    sys.platform == "windows" ? "al.exe" : "al")
fs.mkDir(scratch)
try {
    fs.writeBytes(scratch + "/bad.bin", b"\xFF\xFE\x41")
    fs.writeFile(scratch + "/child.al",
        'import re\ns = readRaw(3)\ncaught = ""\ntry {\n    re.findAll("a", s)\n} catch e {\n    caught = str(type(e))\n}\nassert(caught == "RegexError", "findAll must reject bad UTF-8, got " + caught)\ncaughtSplit = ""\ntry {\n    re.split("a", s)\n} catch e {\n    caughtSplit = str(type(e))\n}\nassert(caughtSplit == "RegexError", "split swallowed the UTF-8 error as no-match, got " + caughtSplit)\nprintln("re-align-child-ok")\n')
    out = os.popen(%"{exe} {scratch}/child.al < {scratch}/bad.bin 2>&1", "r")
    assert(out.contains("re-align-child-ok"), "the UTF-8 alignment arms failed: " + out)
} finally {
    fs.removeTree(scratch)
}

m = re.fullMatch("(a)(b)", "ab")
raisedGroup = ""
try {
    m.group(4294967296)
    assert(false, "group(2^32) silently returned the whole match")
} catch e {
    raisedGroup = str(type(e))
}
assert(raisedGroup == "IndexError" || raisedGroup == "TypeError",
    "group(2^32) must raise, got " + raisedGroup)
println("PASS re error alignment")
