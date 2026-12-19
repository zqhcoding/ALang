#!al
# Guard: the reload structure gate must reject deleting a whole class, the
# same way it rejects adding one or changing its shape. Removing class Helper
# from the new revision used to pass the gate and left the old generation's
# class value in the namespace.
import fs
import os
import path
import sys

scratch = path.join(path.dirName(sys.argv[0]), ".tmp_reload_classdel_" + str(os.pid()))
exe = path.join(path.dirName(path.dirName(path.dirName(path.dirName(sys.argv[0])))), "output", "bin",
    sys.platform == "windows" ? "al.exe" : "al")

v1 = 'version = 1\nclass Helper {\n    tag = 1\n}\n'
v2 = 'version = 2\n'

fs.mkDir(scratch)
try {
    fs.writeFile(scratch + "/lib.al", v1)
    fs.writeFile(scratch + "/user.al", 'import time\nimport lib\nr = reload("lib")\nprintln("reload-ok")\n')
    out1 = os.popen(%"cd {scratch} && {exe} user.al 2>&1", "r")
    assert(out1.contains("reload-ok"), "initial reload failed: " + out1)
    fs.writeFile(scratch + "/lib.al", v2)
    out2 = os.popen(%"cd {scratch} && {exe} user.al 2>&1", "r")
    assert(!out2.contains("reload-ok"), "deleting a whole class passed the structure gate: " + out2)
} finally {
    fs.removeTree(scratch)
}
println("PASS reload class deletion gate")
