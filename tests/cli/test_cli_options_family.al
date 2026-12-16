#!al
# Guard: the CLI option parser binds every value deterministically. A
# flag-shaped token after a value-taking option is either the documented
# bare domain-grant form (capability flags accept an empty value) or a
# refusal ("requires a value") - it is never silently swallowed as the
# option's value. Bare positionals after the entry program (script file or
# --code string) stay script arguments, and the "--" separator contract is
# the documented one: the separator adjacent to the script-argument start is
# consumed, a mid-stream separator stays in argv.
import os
import fs
import sys

ALBIN = void
DEVNULL = void

if sys.platform == "windows" {
    ALBIN = os.getEnv("AL_BIN", "output\\bin\\al.exe")
    DEVNULL = "NUL"
} else {
    ALBIN = os.getEnv("AL_BIN", "output/bin/al")
    DEVNULL = "/dev/null"
}

SCRATCH = "/tmp/alang_cli_options_family"
if sys.platform == "windows" {
    SCRATCH = os.getEnv("TEMP", ".").replace("\\", "/") + "/alang_cli_options_family"
}
if fs.exists(SCRATCH) {
    fs.removeTree(SCRATCH)
}
fs.mkDir(SCRATCH)
ARGVSCRIPT = SCRATCH + "/argv.al"
CHILD = SCRATCH + "/child.al"
PROBE = SCRATCH + "/probe.txt"
fs.writeFile(ARGVSCRIPT, "import sys\n<: str(sys.argv)\n")
fs.writeFile(PROBE, "probe-ok")
fs.writeFile(CHILD, "import fs\n<: fs.readFile(\"" + PROBE + "\")\n")

failures = ""

# run(): one invocation, combined output.
func run(args) {
    return os.popen("\"" + ALBIN + "\" " + args + " 2>&1")
}

# Arm 1: a flag after a bare domain-grant flag composes instead of being
# swallowed: --allow-fs binds the whole domain, --allow-fs-write binds the
# path, and the child runs allowed.
out = run("--permission --allow-fs --allow-fs-write " + SCRATCH + " \"" + CHILD + "\"")
if !out.contains("probe-ok") {
    failures += "bare --allow-fs swallowed the next flag; got: " + out + "; "
}

# Arm 2: options without a bare form refuse a flag-shaped value.
out = run("--code --silent " + ARGVSCRIPT)
if !out.contains("requires a value") {
    failures += "flag after --code was bound as the code string; got: " + out + "; "
}
out = run("-o --jit " + ARGVSCRIPT)
if !out.contains("requires a value") {
    failures += "flag after -o was bound as its value; got: " + out + "; "
}

# Arm 3: a bare domain-grant flag followed by a boolean option still binds
# the whole domain (the boolean option is not swallowed as a value).
out = run("--permission --allow-fs --silent \"" + CHILD + "\"")
if !out.contains("probe-ok") {
    failures += "bare --allow-fs before a boolean option did not bind the domain grant; got: " + out + "; "
}

# Arm 4: negative numbers stay plausible values.
out = run("--max-heap -1 \"" + ARGVSCRIPT + "\"")
# The interpreter can canonicalize the entry path to a different drive alias.
if !out.replace("\\", "/").trim().endsWith("/alang_cli_options_family/argv.al]") {
    failures += "negative number value broke the run; got: " + out + "; "
}

# Arm 5: bare positionals after the script file are script arguments.
out = run("\"" + ARGVSCRIPT + "\" " + SCRATCH + "/extra.al")
if !out.contains("extra.al") {
    failures += "positional after the script was not forwarded; got: " + out + "; "
}

# Arm 6: tokens after the --code entry string are script arguments; the
# entry program still runs.
out = run("--code \"<: 40 + 2\" " + SCRATCH + "/a " + SCRATCH + "/b")
if out.trim() != "42" {
    failures += "--code stopped running after positional tokens appeared; got: " + out + "; "
}

# Arm 7: the separator adjacent to the script-argument start is consumed.
out = run("\"" + ARGVSCRIPT + "\" -- x")
if out.contains("--") {
    failures += "separator adjacent to the script arguments leaked into argv; got: " + out + "; "
}
if !out.contains("x") {
    failures += "separator form lost the script argument; got: " + out + "; "
}

# Arm 8: a mid-stream separator stays in argv (documented contract).
out = run("\"" + ARGVSCRIPT + "\" y -- x")
if !out.contains("--") {
    failures += "mid-stream separator was stripped from argv; got: " + out + "; "
}
if !out.contains("y") || !out.contains("x") {
    failures += "mid-stream separator lost the surrounding arguments; got: " + out + "; "
}

# Arm 9: the separator after a --code entry still forwards script arguments
# without the misplaced-option warning.
out = run("--code \"<: 40 + 2\" -- --permission")
if out.trim() != "42" {
    failures += "separator after --code broke the entry program; got: " + out + "; "
}
if out.contains("after the script path") {
    failures += "separator after --code drew a misplaced-option warning; got: " + out + "; "
}

fs.removeTree(SCRATCH)

assert(failures == "", failures)
<: "test_cli_options_family: PASS"
