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
raised = ""
errPath = ""
if sys.platform == "windows" {
    # chmod is not supported on Windows, so the read-only destination premise
    # cannot be built there. A file occupying the destination root fails the
    # same target-side subdirectory create with the same attribution; the
    # concrete class is FileExistsError (EEXIST, an OSError family member -
    # SPEC 4.2 error tree).
    fs.writeFile(dst, "occupied")
    try {
        fs.copyTree(src, dst)
    } catch e : OSError {
        raised = str(type(e))
        errPath = str(e.path)
    } finally {
        fs.removeTree(base)
    }
    assert(raised == "FileExistsError", "the occupied destination must raise, got " + raised)
} else {
    fs.mkDir(dst)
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
}
assert(errPath.startsWith(dst), "target-side failure attributed the wrong path: " + errPath)
println("PASS copytree error attribution")
