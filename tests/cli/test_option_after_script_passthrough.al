#!al
# Guard: interpreter options typed after the script path stay on the
# pass-through contract - both option parsers stop reading options at the
# first non-option token, so a control option written after the script is
# handed to the script as an ordinary argument and the interpreter does not
# apply it. The loss used to be invisible; now the interpreter prints a
# stderr warning for every control option found after the script path while
# forwarding it verbatim. The "--" separator still forwards script arguments
# without warnings, and options written before the script keep binding.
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

SCRATCH = "/tmp/alang_cli_optpos_guard"
CHILD = SCRATCH + "/child.al"
PROBE = SCRATCH + "/probe.txt"

if fs.exists(SCRATCH) {
    fs.removeTree(SCRATCH)
}
fs.mkDir(SCRATCH)
fs.writeFile(PROBE, "probe-ok")
# The child reads the probe file: an ungated run exits 0 and prints its
# content, a gated run without the fs grant dies on CapabilityError.
fs.writeFile(CHILD, "import fs\n<: fs.readFile(\"" + PROBE + "\")\n")

failures = ""

# Arm 1: boolean control option after the script path is forwarded with a
# warning; the child runs ungated and exits 0.
cmd = "\"" + ALBIN + "\" \"" + CHILD + "\" --permission 2>&1"
out = os.popen(cmd, "r")
rc = os.system("\"" + ALBIN + "\" \"" + CHILD + "\" --permission > " + DEVNULL + " 2>&1")
if rc != 0 {
    failures += "misplaced --permission broke the pass-through contract; rc=" + str(rc) + "; "
}
if !out.contains("probe-ok") {
    failures += "misplaced --permission was not forwarded to the script; got: " + out + "; "
}
if !out.contains("after the script path") {
    failures += "misplaced --permission lacks the placement warning; got: " + out + "; "
}

# Arm 2: short control option after the script path warns too.
rc = os.system("\"" + ALBIN + "\" \"" + CHILD + "\" -A > " + DEVNULL + " 2>&1")
if rc != 0 {
    failures += "misplaced -A broke the pass-through contract; rc=" + str(rc) + "; "
}
cmd = "\"" + ALBIN + "\" \"" + CHILD + "\" -A 2>&1"
out = os.popen(cmd, "r")
if !out.contains("'-A'") {
    failures += "misplaced -A lacks the placement warning; got: " + out + "; "
}

# Arm 3: value-taking control option after the script path: the value stays
# bound to the option, both tokens are forwarded, and the warning names the
# option.
cmd = "\"" + ALBIN + "\" \"" + CHILD + "\" --max-coroutines 4 2>&1"
out = os.popen(cmd, "r")
rc = os.system("\"" + ALBIN + "\" \"" + CHILD + "\" --max-coroutines 4 > " + DEVNULL + " 2>&1")
if rc != 0 {
    failures += "misplaced --max-coroutines broke the pass-through contract; rc=" + str(rc) + "; "
}
if !out.contains("probe-ok") {
    failures += "misplaced --max-coroutines lost its script arguments; got: " + out + "; "
}
if !out.contains("'--max-coroutines'") {
    failures += "misplaced --max-coroutines lacks the placement warning; got: " + out + "; "
}

# Arm 4: the "--" separator forwards script arguments verbatim and the
# warning scan stops at it.
cmd = "\"" + ALBIN + "\" --code \"<: 40 + 2\" -- --permission 2>&1"
out = os.popen(cmd, "r")
if out.trim() != "42" {
    failures += "separator form broke script arguments; got: " + out + "; "
}
if out.contains("after the script path") {
    failures += "separator form drew a misplaced-option warning; got: " + out + "; "
}

# Arm 5: control options before the script still bind (the gate denies the
# child).
cmd = "\"" + ALBIN + "\" --permission \"" + CHILD + "\" 2>&1"
out = os.popen(cmd, "r")
if !out.contains("CapabilityError") {
    failures += "correctly placed --permission did not gate fs.read; got: " + out + "; "
}

# Arm 6: an ordinary run draws no warning (no false positives).
cmd = "\"" + ALBIN + "\" \"" + CHILD + "\" 2>&1"
out = os.popen(cmd, "r")
if !out.contains("probe-ok") {
    failures += "plain run broke; got: " + out + "; "
}
if out.contains("after the script path") {
    failures += "plain run drew a misplaced-option warning; got: " + out + "; "
}

fs.removeTree(SCRATCH)

assert(failures == "", failures)
<: "test_option_after_script_passthrough: PASS"
