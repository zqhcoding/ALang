#!al
# Guard: a failed import that nobody catches must not leave the failed
# module body's exit handler registered. The caught form revokes it; the
# uncaught form used to fire the handler once at process exit, so a module
# that failed to load still ran its exit side effect.
import fs
import os
import path
import sys

scratch = path.join(path.dirName(sys.argv[0]), ".tmp_failed_import_uncaught_" + str(os.pid()))
exe = path.join(path.dirName(path.dirName(path.dirName(sys.argv[0]))), "output", "bin",
    sys.platform == "windows" ? "al.exe" : "al")

lib = 'registerExitHandler(function() { print("GHOST-EH") })\nthrow "lib boom"\n'
user = 'import lib\nprintln("after import")\n'

fs.mkDir(scratch)
try {
    fs.writeFile(scratch + "/lib.al", lib)
    fs.writeFile(scratch + "/user.al", user)
    out = os.popen(%"cd {scratch} && {exe} user.al 2>&1", "r")
    assert(!out.contains("after import"), "the child ran past the failed import: " + out)
    assert(out.contains("lib boom"), "the child did not report the import failure: " + out)
    n = str(out).split("GHOST-EH").len - 1
    assert(n == 0, "an uncaught failed import's exit handler fired at exit")
} finally {
    fs.removeTree(scratch)
}
println("PASS uncaught failed import revokes its exit handler")
