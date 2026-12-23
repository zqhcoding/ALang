#!al
# Guard: the fs-write quota of a run reaches a POSIX managed child as a
# file-size limit, so a spawned program cannot write a file larger than the
# quota. Without the quota the same child writes the full file.
import os
import sys
import path
import fs

function SysExec() { return sys.executable }
function EntryDir() { return path.dirName(sys.argv[0]) }

if sys.platform == "windows" {
    print("SKIP os child fs limit on Windows")
} else {
    bin = SysExec()
    dir = EntryDir()
    scratch = os.mkTmpDir()
    real = fs.realpath(scratch)
    out = real + "/big.bin"
    parent = dir + "/child_fs_parent.al"

    plain = os.popen("\"" + bin + "\" \"" + parent + "\" \"" + out + "\" 2>&1")
    assert(plain.find("CHILD-EXIT:0") >= 0, "the unquoted child did not finish cleanly: " + plain)
    assert(fs.size(out) == 40960, "unexpected file size without a quota: " + str(fs.size(out)))
    fs.removeFile(out)

    limited = os.popen("\"" + bin + "\" --max-fs-bytes=8192 \"" + parent + "\" \"" + out + "\" 2>&1")
    assert(limited.find("CHILD-EXIT:0") < 0, "the child wrote past the fs quota: " + limited)
    size = fs.size(out)
    assert(size > 0 && size <= 8192, "the file must stop at the quota, got " + str(size))
    fs.removeTree(scratch)
    print("PASS os child fs limit")
}
