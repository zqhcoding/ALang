#!al
# Pre-declaration (bare name on its own line) counter-example: reading the
# declared name after an if without an else branch is a compile error (the
# false path reaches the read unassigned). The SPEC runner judges by exit
# code, so the error case runs in a child process and the parent asserts the
# compiler rejected it.
import fs
import os
import sys
import time

src = "h\nready = true\nif ready {\n    h = 1\n}\nprint(h)\n"
tmpRoot = os.getEnv("TMPDIR")
if tmpRoot == void || tmpRoot == "" {
    tmpRoot = os.getEnv("TEMP")
    if tmpRoot == void || tmpRoot == "" {
        tmpRoot = "/tmp"
    }
}
childPath = tmpRoot + "/al_spec_predecl_child_" + str(time.timeMs()) + ".al"
fs.writeFile(childPath, src)

ALBIN = void
if sys.platform == "windows" {
    ALBIN = os.getEnv("AL_BIN", "output\\bin\\al.exe")
} else {
    ALBIN = os.getEnv("AL_BIN", "output/bin/al")
}
out = os.popen("\"" + ALBIN + "\" \"" + childPath + "\" 2>&1", "r")
fs.removeFile(childPath)
assert(out.contains("may be uninitialized"),
       "the read after an if without else must be a compile error; output:\n" + out)

<: "PASS predecl missing else counter-example\n"
