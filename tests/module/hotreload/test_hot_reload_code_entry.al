#!al
# Guard: reload works for a --code entry. A --code run has no entry
# directory, so a bare module name cannot address a source module (its
# registry id is a hash form); the source file path is the working form.
# The driver runs in a child interpreter with the working directory set to
# the scratch directory, so the relative path resolves like fs.* paths. The
# driver source uses single-quoted string literals so the popen command
# stays shell-safe on every platform.

import fs
import os
import path
import sys

binName = "al"
if sys.platform == "windows" {
    binName = "al.exe"
}
exe = path.join(path.dirName(path.dirName(path.dirName(path.dirName(sys.argv[0])))), "output", "bin", binName)
assert(fs.isFile(exe), "interpreter not found at " + exe)

scratch = path.resolve(path.join(path.dirName(sys.argv[0]), ".tmp_hot_reload_code_" + str(os.pid())))

libV1 = 'version = 1
function Compute(x) {
    return x * 3
}
'
libV2 = 'version = 2
function Compute(x) {
    return x * 9
}
'

driverCode = "import lib\nimport fs\nimport path\n"
driverCode += "ns = reload('lib.al')\n"
driverCode += "assert(ns.Compute(10) == 30, 'the relative path reloads under a --code entry')\n"
driverCode += "ns = reload(path.resolve('lib.al'))\n"
driverCode += "assert(ns.Compute(10) == 30, 'an absolute path reloads under a --code entry')\n"
driverCode += "msg = ''\n"
driverCode += "try {\n    reload('lib')\n} catch e {\n    msg = str(e)\n}\n"
driverCode += "assert(msg.contains('is not loaded'), 'a bare name cannot address a --code module id, got: ' + msg)\n"
driverCode += "print('CODE-RELOAD-OK')\n"

checkCode = "import lib\n"
checkCode += "ns = reload('lib.al')\n"
checkCode += "assert(ns.Compute(10) == 90, 'the new revision takes effect after the file changed')\n"
checkCode += "print('CODE-RELOAD-V2-OK')\n"

# cmd's argument parsing folds newlines into blanks; a single-line form with
# the same statements works there (ALang reads space-separated statements),
# so pass the driver on one line on Windows.
if sys.platform == "windows" {
    driverCode = str(driverCode).replace("\n", " ")
    checkCode = str(checkCode).replace("\n", " ")
}

if fs.exists(scratch) {
    fs.removeTree(scratch)
}
fs.mkDir(scratch)
try {
    fs.writeFile(path.join(scratch, "lib.al"), libV1)
    fs.writeFile(path.join(scratch, "lib_v2.al"), libV2)
    savedCwd = os.getCwd()
    os.chDir(scratch)
    try {
        out = os.popen("\"" + exe + "\" --code \"" + driverCode + "\" 2>&1", "r")
        assert(out.contains("CODE-RELOAD-OK"), "the --code reload driver failed:\n" + out)
        fs.copyFile(path.join(scratch, "lib_v2.al"), path.join(scratch, "lib.al"))
        out = os.popen("\"" + exe + "\" --code \"" + checkCode + "\" 2>&1", "r")
        assert(out.contains("CODE-RELOAD-V2-OK"), "the --code new-revision check failed:\n" + out)
    } finally {
        os.chDir(savedCwd)
    }
} finally {
    fs.removeTree(scratch)
}
<: "PASS hot reload code entry"
