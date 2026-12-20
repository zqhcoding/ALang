#!al
# Guard: the reload structure gate must reject deleting a whole class, the
# same way it rejects adding one or changing its shape. Removing class Helper
# from the new revision used to pass the gate and left the old generation's
# class value in the namespace.
#
# The deletion only exists for a process that imported the v1 revision
# first, so the child script performs the whole sequence itself: import the
# v1 source, rewrite lib.al to the class-less v2, then reload in-process.
# The previous harness rewrote lib.al BEFORE launching the second child, so
# that child imported the class-less source directly and the reload had no
# removed class to detect.
import fs
import os
import path
import sys

scratch = path.join(path.dirName(sys.argv[0]), ".tmp_reload_classdel_" + str(os.pid()))
exe = path.join(path.dirName(path.dirName(path.dirName(path.dirName(sys.argv[0])))), "output", "bin",
    sys.platform == "windows" ? "al.exe" : "al")

v1 = 'version = 1\nclass Helper {\n    tag = 1\n}\n'
v2 = 'version = 2\n'

child = 'import lib\nimport fs\nassert(lib.Helper != void, "the v1 class is present at import")\n'
child += 'fs.writeFile("lib.al", ' + '%"' + v2 + '")\n'
child += 'try {\n    reload("lib")\n    println("GATE-FAIL: deleting a whole class passed the structure gate")\n} catch e {\n    println("GATE-RESULT: " + str(e))\n}\n'

fs.mkDir(scratch)
try {
    fs.writeFile(scratch + "/lib.al", v1)
    fs.writeFile(scratch + "/user.al", child)
    out = os.popen(%"cd {scratch} && {exe} user.al 2>&1", "r")
    assert(out.contains("GATE-RESULT:") && !out.contains("GATE-FAIL"),
        "the class deletion guard did not run cleanly: " + out)
    assert(out.contains("was removed"), "the gate rejected the reload for the wrong reason: " + out)
} finally {
    fs.removeTree(scratch)
}
println("PASS reload class deletion gate")
