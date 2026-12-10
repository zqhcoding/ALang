#!al
# Guard: toggle options documented as "--name[=disable]" must never swallow
# the script path. -b/-r/-j were registered as required-value options, so
# `al -b script.al` bound the script path as the option value, left no
# positional, and executed the "?" placeholder scriptFile as a code string
# ([Separator: ?] lexer error, exit 0). Contract pinned: every bare toggle
# form runs the script; every attached =disable form applies the disable;
# the -o FILE option still binds its next token as a value.
import os
import fs
import sys

isWin = sys.platform == "windows"
ALBIN = void
NULDEV = void
if isWin {
    ALBIN = os.getEnv("AL_BIN", "output\\bin\\al.exe")
    NULDEV = " > NUL 2>&1"
} else {
    ALBIN = os.getEnv("AL_BIN", "output/bin/al")
    NULDEV = " > /dev/null 2>&1"
}

SCRATCH = "/tmp/alang_cli_toggle_guard"
CHILD = SCRATCH + "/child.al"
OUTFILE = SCRATCH + "/dump.bin"

if fs.exists(SCRATCH) {
    fs.removeTree(SCRATCH)
}
fs.mkDir(SCRATCH)
fs.writeFile(CHILD, "<: \"toggle-child-ok\\n\"\n")

failures = ""

# Bare toggle forms must run the script.
for flags : ["-b", "--bytecode-cache", "-j", "--jit", "-r"] {
    out = os.popen("\"" + ALBIN + "\" " + flags + " \"" + CHILD + "\"", "r")
    if !out.contains("toggle-child-ok") {
        failures += %"bare {flags} must run the script; got: {out}; "
    }
}

# Attached disable forms must apply the disable and still run the script.
for flags : ["-b=disable", "--bytecode-cache=disable", "-j=disable", "--jit=disable"] {
    out = os.popen("\"" + ALBIN + "\" " + flags + " \"" + CHILD + "\"", "r")
    if !out.contains("toggle-child-ok") {
        failures += %"attached {flags} must run the script; got: {out}; "
    }
}

# --run=disable is compile-only: the script must not execute (no output)
# and the invocation must still exit cleanly.
for flags : ["-r=disable", "--run=disable", "--interpret=disable"] {
    out = os.popen("\"" + ALBIN + "\" " + flags + " \"" + CHILD + "\"", "r")
    if out.contains("toggle-child-ok") {
        failures += %"attached {flags} must compile without running; got: {out}; "
    }
    rc = os.system("\"" + ALBIN + "\" " + flags + " \"" + CHILD + "\"" + NULDEV)
    if rc != 0 {
        failures += %"attached {flags} compile-only run must exit cleanly; rc={rc}; "
    }
}

# -o keeps its required value: the next token is the output file, and the
# script runs with compile-only-to-file semantics (no program output).
rc = os.system("\"" + ALBIN + "\" -o \"" + OUTFILE + "\" \"" + CHILD + "\"" + NULDEV)
if rc != 0 {
    failures += "-o FILE must bind the next token and exit cleanly; rc=" + str(rc) + "; "
}

if failures != "" {
    assert(false, failures)
}
<: "PASS cli toggle option value guard\n"
