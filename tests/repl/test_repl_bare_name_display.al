#!al
# Guard: the REPL keeps the interactive value-display behavior for a lone
# name. In eval/exec frames a bare identifier on its own line is a READ (the
# value is displayed), not a declaration (4.8's UseDictAccess carve-out).
# Piping "val = 5" then "val" must print 5, and piping an unbound name must
# surface the undefined-symbol error instead of silently declaring it.
import fs
import os
import sys
import time

ALBIN = void

if sys.platform == "windows" {
    ALBIN = os.getEnv("AL_BIN", "output\\bin\\al.exe")
} else {
    ALBIN = os.getEnv("AL_BIN", "output/bin/al")
}

tmpRoot = os.getEnv("TMPDIR")
if tmpRoot == void || tmpRoot == "" {
    tmpRoot = os.getEnv("TEMP")
    if tmpRoot == void || tmpRoot == "" {
        tmpRoot = "/tmp"
    }
}
inputPath = tmpRoot + "/al_repl_bare_name_" + str(time.timeMs()) + ".txt"

# Case 1: a bound name alone on a line displays its value.
fs.writeFile(inputPath, "val = 5\nval\n/quit\n")
out = os.popen("\"" + ALBIN + "\" repl/repl.al < \"" + inputPath + "\"", "r")
fs.removeFile(inputPath)
assert(out.contains("5"),
       "REPL did not display the bound name's value; output:\n" + out)

# Case 2: an unbound name alone on a line errors instead of silently
# declaring (the legacy read behavior drives the guiding errors).
fs.writeFile(inputPath, "go work()\n/quit\n")
out2 = os.popen("\"" + ALBIN + "\" repl/repl.al < \"" + inputPath + "\"", "r")
fs.removeFile(inputPath)
assert(out2.contains("not defined symbol"),
       "REPL swallowed the undefined-name error; output:\n" + out2)

<: "test_repl_bare_name_display: PASS\n"
