#!al
# Guard: reload state preservation must cover indirect writes too. A body
# assignment to an existing name fills-if-absent (keeps the preserved value),
# but a function called from the re-run body used to punch its write through
# the namespace, replacing the preserved value. Self-child pattern with a
# fixture module generated per run.
import fs
import os
import path
import sys

scratch = path.join(path.dirName(sys.argv[0]), ".tmp_reload_state_" + str(os.pid()))
exe = path.join(path.dirName(path.dirName(path.dirName(path.dirName(sys.argv[0])))), "output", "bin",
    sys.platform == "windows" ? "al.exe" : "al")

v1 = 'counter = 0\nfunction Bump() {\n    extern counter\n    counter = counter + 1\n}\n'
v2 = 'counter = 0\nfunction Bump() {\n    extern counter\n    counter = counter + 1\n}\nBump()\n'
user = 'import time\nimport lib as m\nm.counter = 5\nr = reload("lib")\nprintln("counter=" + str(m.counter))\n'

fs.mkDir(scratch)
try {
    fs.writeFile(scratch + "/lib.al", v1)
    fs.writeFile(scratch + "/user.al", user)
    out = os.popen(%"cd {scratch} && {exe} user.al 2>&1", "r")
    assert(out.contains("counter=5"), "reload state punch-through: " + out)
    fs.writeFile(scratch + "/lib.al", v2)
    fs.writeFile(scratch + "/user.al", 'import time\nimport lib as m\nm.counter = 5\nr = reload("lib")\ntime.sleep(0.1)\nprintln("counter=" + str(m.counter))\n')
    out2 = os.popen(%"cd {scratch} && {exe} user.al 2>&1", "r")
    assert(out2.contains("counter=6"), "the body's own Bump call must run: " + out2)
} finally {
    fs.removeTree(scratch)
}
println("PASS reload state preservation")
