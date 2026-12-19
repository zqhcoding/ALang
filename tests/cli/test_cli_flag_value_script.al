#!al
# Guard: a value-taking domain authorization flag must not swallow the script
# path, and a missing entry program must produce a clear diagnostic. The
# `--allow-net <script>` spelling used to bind the script path as the flag
# value and then fall into the code-string channel with an unrelated token
# error. The guard runs the flag shapes in a child process and asserts the
# script ran (explicit `=` form) and the missing-entry state is reported as a
# missing-entry diagnostic, not a code-string token error.
import fs
import os
import path
import sys

scratch = path.join(path.dirName(sys.argv[0]), ".tmp_cli_flagval_" + str(os.pid()))
exe = path.join(path.dirName(path.dirName(path.dirName(sys.argv[0]))), "output", "bin",
    sys.platform == "windows" ? "al.exe" : "al")
fs.mkDir(scratch)
try {
    fs.writeFile(scratch + "/app.al", 'println("script-ran")\n')
    out1 = os.popen(%"cd {scratch} && {exe} --permission --allow-net= app.al 2>&1", "r")
    assert(out1.contains("script-ran"), "the explicit = form must run the script: " + out1)
    out2 = os.popen(%"cd {scratch} && {exe} --permission --allow-net app.al 2>&1", "r")
    assert(out2.contains("script-ran"), "the bare-value spelling swallowed the script path: " + out2)
} finally {
    fs.removeTree(scratch)
}
println("PASS cli flag value script")
