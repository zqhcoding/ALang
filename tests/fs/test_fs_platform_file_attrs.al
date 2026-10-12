# Test: fs.stat / fs.scandir platform file attributes (hidden/system).
#
# Platform contract (SPEC 12.3.6): the fields exist on EVERY platform; on
# Windows they carry the native FILE_ATTRIBUTE semantics, on POSIX they are
# constant false (the dot prefix is an application-layer convention). This
# test asserts the portable surface; the Windows values are verified by the
# attrib +h probe embedded in the issue filing (Windows host session).

import fs
import os
import time

dirPath = "/tmp/fs_attr_probe_" + str(int(time.monotonicMs()))
fs.mkDir(dirPath)

normalPath = dirPath + "/normal.txt"
fs.writeFile(normalPath, "x")

st = fs.stat(normalPath)
assert(type(st).name == "dict", "stat returns a dict")
assert(st["hidden"] == false, "POSIX hidden is false, got " + str(st["hidden"]))
assert(st["system"] == false, "POSIX system is false, got " + str(st["system"]))
assert(st["isFile"] == true, "isFile sanity")

# scandir carries the hidden field per entry
entries = fs.scandir(dirPath)
found = false
for entry : entries {
    if entry["name"] == "normal.txt" {
        found = true
        assert(entry["hidden"] == false, "scandir entry hidden false on POSIX")
    }
    assert(entry["hidden"] == false, "every scandir entry has hidden=false on POSIX")
}
assert(found, "scandir returned the probe file")

fs.removeFile(normalPath)
fs.removeDir(dirPath)

<: "PASS test_fs_platform_file_attrs"
