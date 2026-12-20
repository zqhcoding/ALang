#!al
# Guard: a module body whose import fails must not leave its exit handlers
# registered. The body's side effects roll back with the failed import (the
# namespace dies, the module goes to the failed set), so a registerExitHandler
# the body executed must not fire at exit. Self-child pattern because the
# handlers fire at exit.
import fs
import os
import path
import sys

scratch = path.join(path.dirName(sys.argv[0]), ".tmp_failed_import_eh_" + str(os.pid()))
exe = path.join(path.dirName(path.dirName(path.dirName(sys.argv[0]))), "output", "bin",
    sys.platform == "windows" ? "al.exe" : "al")

lib = 'registerExitHandler(function() { print("GHOST-EH") })\nthrow "lib boom"\n'
user = 'try {\n    import lib\n} catch e {\n    println("caught: " + str(e))\n}\n'

fs.mkDir(scratch)
try {
    fs.writeFile(scratch + "/lib.al", lib)
    fs.writeFile(scratch + "/user.al", user)
    out = os.popen(%"cd {scratch} && {exe} user.al 2>&1", "r")
    assert(out.contains("caught"), "child did not observe the import failure: " + out)
    n = str(out).split("GHOST-EH").len - 1
    assert(n == 0, "a failed import's exit handler fired at exit")
} finally {
    fs.removeTree(scratch)
}
println("PASS failed import exit handler revoked")
