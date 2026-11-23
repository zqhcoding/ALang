#!al
# Guard: interpreter options are rejected when they appear after the script
# path. Both option parsers stop reading options at the first non-option
# token, so a safety flag written after the script used to be handed to the
# script as an ordinary argument: the capability gate stayed open and the
# process exited zero. Now the invocation fails with an error and a non-zero
# exit code. The "--" separator still forwards arguments to the script, and
# options written before the script keep working.
import os
import fs
import sys

if sys.platform == "windows" {
    ALBIN = os.getEnv("AL_BIN", "output\\bin\\al.exe")
} else {
    ALBIN = os.getEnv("AL_BIN", "output/bin/al")
}

SCRATCH = "/tmp/alang_cli_optpos_guard"
CHILD = SCRATCH + "/child.al"

if fs.exists(SCRATCH) {
    fs.removeTree(SCRATCH)
}
fs.mkDir(SCRATCH)
# Gated child: touches the fs.read gate so a correctly placed --permission
# denies it (exit 1) and a misplacement that opened the gate would exit 0.
fs.writeFile(CHILD, "import fs\n<: fs.readFile(\"/etc/hostname\")\n")

failures = ""

# Arm 1: boolean governance flag after the script path fails closed.
cmd = "\"" + ALBIN + "\" \"" + CHILD + "\" --permission 2>&1"
out = os.popen(cmd, "r")
rc = os.system("\"" + ALBIN + "\" \"" + CHILD + "\" --permission > /dev/null 2>&1")
if rc == 0 {
    failures += "misplaced --permission exited 0 (fail-open); "
}
if !out.contains("after the script path") {
    failures += "misplaced --permission lacks the placement error; got: " + out + "; "
}
if !out.contains("--permission") {
    failures += "placement error does not name the offending flag; got: " + out + "; "
}

# Arm 2: short governance flag after the script path fails closed too.
rc = os.system("\"" + ALBIN + "\" \"" + CHILD + "\" -A > /dev/null 2>&1")
if rc == 0 {
    failures += "misplaced -A exited 0 (fail-open); "
}

# Arm 3: value-taking governance flag after the script path fails closed.
rc = os.system("\"" + ALBIN + "\" \"" + CHILD + "\" --max-coroutines 4 > /dev/null 2>&1")
if rc == 0 {
    failures += "misplaced --max-coroutines exited 0 (fail-open); "
}

# Arm 4: the "--" separator still forwards script arguments verbatim.
cmd = "\"" + ALBIN + "\" --code \"<: 40 + 2\" -- --permission 2>&1"
out = os.popen(cmd, "r")
if out.trim() != "42" {
    failures += "separator form broke script arguments; got: " + out + "; "
}

# Arm 5: flags before the script still bind (the gate denies the child).
cmd = "\"" + ALBIN + "\" --permission \"" + CHILD + "\" 2>&1"
out = os.popen(cmd, "r")
if !out.contains("CapabilityError") {
    failures += "correctly placed --permission did not gate fs.read; got: " + out + "; "
}

fs.removeTree(SCRATCH)

assert(failures == "", failures)
<: "test_option_after_script_reject: PASS"
