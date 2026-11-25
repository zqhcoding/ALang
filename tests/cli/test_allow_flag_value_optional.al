#!al
# Guard: the value-taking --allow-* flags advertise the value-optional form
# ("repeatable; no PATH = all") in --help and SPEC, but the option parser
# treats them as mandatory-argument, so `al --permission --allow-fs-read
# script.al` swallows the script path as the flag value and never runs the
# script (observed 2026-11-25: REPL-style token error instead). Contract
# pinned: a trailing --allow-* with no value grants the whole domain and
# the script executes.
import os
import fs
import sys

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

out = os.popen("\"" + ALBIN + "\" --permission --allow-fs-read \"" + CHILD + "\" 2>&1", "r")
assert(out.contains("grant-all-ok"),
       %"bare --allow-fs-read must grant the fs.read domain and run the script; got: {out}")
<: "PASS allow flag value-optional guard\n"
