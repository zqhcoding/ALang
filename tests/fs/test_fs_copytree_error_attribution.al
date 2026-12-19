#!al
# Guard: copyTree failure attribution must name the target path for
# target-side failures. A subdirectory-create failure used to be attributed to
# the source path, sending the operator to the wrong tree.
import fs
import path
import sys
import time

base = path.join(path.dirName(fs.realpath(sys.argv[0])), "ct_err_" + str(time.timeNs()))
src = base + "/src"
dst = base + "/dst"
fs.mkDir(src + "/a", true)
fs.writeFile(src + "/a/f.txt", "f")
fs.mkDir(dst)
raised = ""
errPath = ""
try {
    fs.chmod(dst, 365)
    fs.copyTree(src, dst)
} catch e : OSError {
    raised = str(type(e))
    errPath = str(e.path)
} finally {
    fs.chmod(dst, 493)
    fs.removeTree(base)
}
assert(raised == "OSError", "the read-only destination must raise, got " + raised)
assert(errPath.startsWith(dst), "target-side failure attributed the wrong path: " + errPath)
println("PASS copytree error attribution")
