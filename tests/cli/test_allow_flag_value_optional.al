#!al
# Guard: value-taking --allow-* flags require a value. The whole-domain grant
# is the documented empty-value form (`--allow-fs-read=`); the bare space
# form (`--allow-fs-read script.al`) consumes the next token as its value, so
# the script never runs. Both --help and SPEC now state this contract.
import os
import fs
import sys

ALBIN = void

if sys.platform == "windows" {
    ALBIN = os.getEnv("AL_BIN", "output\\bin\\al.exe")
} else {
    ALBIN = os.getEnv("AL_BIN", "output/bin/al")
}

SCRATCH = "/tmp/alang_cli_allow_flag_value_optional_guard"
CHILD = SCRATCH + "/child.al"
PROBE = SCRATCH + "/probe.txt"

if fs.exists(SCRATCH) {
    fs.removeTree(SCRATCH)
}
fs.mkDir(SCRATCH)
fs.writeFile(PROBE, "grant-all-ok")
fs.writeFile(CHILD, "import fs\n<: fs.readFile(\"" + PROBE + "\")\n")

# Documented whole-domain form: empty value after '=' grants all fs reads and
# the script executes.
out = os.popen("\"" + ALBIN + "\" --permission --allow-fs-read= \"" + CHILD + "\" 2>&1", "r")
assert(out.contains("grant-all-ok"),
       %"--allow-fs-read= must grant the fs.read domain and run the script; got: {out}")

# The value is mandatory: the space form takes the script path as its value,
# so the child must not run.
out2 = os.popen("\"" + ALBIN + "\" --permission --allow-fs-read \"" + CHILD + "\" 2>&1", "r")
assert(!out2.contains("grant-all-ok"),
       %"bare --allow-fs-read must not run the swallowed script path; got: {out2}")

fs.removeTree(SCRATCH)
<: "PASS allow flag value contract guard\n"
