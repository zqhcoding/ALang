#!al
# Guard: reload must not accumulate exit handlers. Re-running the module body
# legitimately re-runs registerExitHandler, but the previous generation's
# registration used to stay alive, so every reload added one more handler
# invocation at exit. The contract: exactly one handler runs per live
# registration after any number of reloads. Self-child pattern because the
# handlers fire at exit.
import fs
import os
import path
import sys

scratch = path.join(path.dirName(sys.argv[0]), ".tmp_reload_eh_" + str(os.pid()))
exe = path.join(path.dirName(path.dirName(path.dirName(path.dirName(sys.argv[0])))), "output", "bin",
    sys.platform == "windows" ? "al.exe" : "al")

v1 = 'registerExitHandler(function() { print("EH") })\n'
user = 'import time\nimport lib\ntime.sleep(0.05)\nr = reload("lib")\nprintln("reloaded")\n'

fs.mkDir(scratch)
try {
    fs.writeFile(scratch + "/lib.al", v1)
    fs.writeFile(scratch + "/user.al", user)
    out = os.popen(%"cd {scratch} && {exe} user.al 2>&1", "r")
    assert(out.contains("reloaded"), "child did not finish: " + out)
    n = str(out).split("EH").len - 1
    assert(n == 1, "reload accumulated exit handlers: " + str(n) + " invocations")
} finally {
    fs.removeTree(scratch)
}
println("PASS reload exit handler dedup")
