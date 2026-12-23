#!al
import os
import fs

base = os.tmpDir()
d = os.mkTmpDir("check_")
assert(d.find("alt_root") >= 0, "tmp entry outside configured root: " + d)
fs.writeFile(d + "/a.txt", "ok")
assert(fs.readFile(d + "/a.txt") == "ok", "tmp write did not round-trip")
try {
    os.mkTmpDir("../escape")
    assert(false, "path-separator prefix must be rejected")
} catch e : ValueError {
}
