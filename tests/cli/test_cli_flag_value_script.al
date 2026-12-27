#!al
# Guard: a value-taking domain authorization flag binds the token after it,
# so the space form passes the script path to the option and leaves no entry
# program. That missing entry is reported as a missing script, not as a
# code-string token error. The explicit `=` form grants the domain and runs
# the script. A run with no positional token at all boots the REPL, which
# refuses under gating with guidance instead of evaluating anything. The
# guard runs the flag shapes in a child process.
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
    assert(!out2.contains("script-ran"), "the space form binds the script path as the option value, so the script must not run: " + out2)
    assert(out2.contains("no script given"), "the missing entry must be reported as a missing script: " + out2)
    assert(!out2.contains("can not handle token"), "the missing entry must not surface as a code-string token error: " + out2)
    out3 = os.popen(%"cd {scratch} && {exe} --permission 2>&1", "r")
    assert(out3.contains("REPL requires dynamic evaluation"),
           "a gated run without an entry program boots the REPL, which refuses with guidance: " + out3)
    assert(!out3.contains("script-ran"), "the gated no-entry run must not execute any script: " + out3)
} finally {
    fs.removeTree(scratch)
}
println("PASS cli flag value script")
