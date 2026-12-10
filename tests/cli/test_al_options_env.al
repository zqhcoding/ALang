#!al
# Guard: the AL_OPTIONS environment channel applies control options before
# the command line, so a host can keep the capability gate on regardless of
# how the command line is assembled. Only control options are accepted -
# anything else exits with an error instead of being ignored. Every accepted
# pickup prints a "Picked up AL_OPTIONS=..." line on stderr, and clearing
# the variable restores the plain command-line behavior.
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

SCRATCH = "/tmp/alang_cli_aloptions_guard"
CHILD = SCRATCH + "/child.al"
PROBE = SCRATCH + "/probe.txt"

if fs.exists(SCRATCH) {
    fs.removeTree(SCRATCH)
}
fs.mkDir(SCRATCH)
fs.writeFile(PROBE, "probe-ok")
fs.writeFile(CHILD, "import fs\n<: fs.readFile(\"" + PROBE + "\")\n")

failures = ""

# Arm 1: --permission picked up from the environment turns the gate on; the
# child's fs read is denied even though the command line mentions nothing.
os.setEnv("AL_OPTIONS", "--permission")
cmd = "\"" + ALBIN + "\" \"" + CHILD + "\" 2>&1"
out = os.popen(cmd, "r")
rc = os.system("\"" + ALBIN + "\" \"" + CHILD + "\" > " + DEVNULL + " 2>&1")
if rc == 0 {
    failures += "AL_OPTIONS=--permission did not gate the child's fs.read; rc=" + str(rc) + "; "
}
if !out.contains("Picked up AL_OPTIONS=--permission") {
    failures += "pickup lacks the Picked up marker; got: " + out + "; "
}
if !out.contains("CapabilityError") {
    failures += "AL_OPTIONS=--permission did not produce a capability denial; got: " + out + "; "
}

# Arm 2: a grant picked up from the environment is applied - the gate is on
# but the fs domain is granted, so the child reads the probe file.
os.setEnv("AL_OPTIONS", "--allow-fs=")
cmd = "\"" + ALBIN + "\" \"" + CHILD + "\" 2>&1"
out = os.popen(cmd, "r")
if !out.contains("probe-ok") {
    failures += "AL_OPTIONS grant was not applied; got: " + out + "; "
}

# Arm 3: a non-control option in the variable exits with an error instead of
# being ignored; the child never runs.
os.setEnv("AL_OPTIONS", "--run")
cmd = "\"" + ALBIN + "\" \"" + CHILD + "\" 2>&1"
out = os.popen(cmd, "r")
rc = os.system("\"" + ALBIN + "\" \"" + CHILD + "\" > " + DEVNULL + " 2>&1")
if rc == 0 {
    failures += "AL_OPTIONS with a non-control option exited 0; rc=" + str(rc) + "; "
}
if !out.contains("only accepts control options") {
    failures += "AL_OPTIONS rejection lacks the reason; got: " + out + "; "
}
if out.contains("probe-ok") {
    failures += "rejected AL_OPTIONS still ran the child; got: " + out + "; "
}

# Arm 4: the short form of --allow-all is accepted in the variable.
os.setEnv("AL_OPTIONS", "-A")
cmd = "\"" + ALBIN + "\" \"" + CHILD + "\" 2>&1"
out = os.popen(cmd, "r")
if !out.contains("probe-ok") {
    failures += "AL_OPTIONS=-A was rejected; got: " + out + "; "
}
if !out.contains("Picked up AL_OPTIONS=-A") {
    failures += "short-form pickup lacks the Picked up marker; got: " + out + "; "
}

# Arm 6: a budget option is applied through the environment; the run still
# executes normally (budgets are not gating options).
os.setEnv("AL_OPTIONS", "--max-output-bytes=1048576")
cmd = "\"" + ALBIN + "\" \"" + CHILD + "\" 2>&1"
out = os.popen(cmd, "r")
rc = os.system("\"" + ALBIN + "\" \"" + CHILD + "\" > " + DEVNULL + " 2>&1")
if !out.contains("probe-ok") {
    failures += "AL_OPTIONS=--max-output-bytes was not applied; got: " + out + "; "
}
if rc != 0 {
    failures += "AL_OPTIONS=--max-output-bytes aborted the run; rc=" + str(rc) + "; "
}

# Arm 7: --capability-scan is a top-level scan mode, not a control option;
# the environment channel rejects it instead of half-applying it.
os.setEnv("AL_OPTIONS", "--capability-scan")
cmd = "\"" + ALBIN + "\" \"" + CHILD + "\" 2>&1"
out = os.popen(cmd, "r")
rc = os.system("\"" + ALBIN + "\" \"" + CHILD + "\" > " + DEVNULL + " 2>&1")
if rc == 0 {
    failures += "AL_OPTIONS=--capability-scan exited 0; rc=" + str(rc) + "; "
}
if !out.contains("only accepts control options") {
    failures += "AL_OPTIONS=--capability-scan rejection lacks the reason; got: " + out + "; "
}
if out.contains("probe-ok") {
    failures += "rejected --capability-scan still ran the child; got: " + out + "; "
}

# Arm 5: clearing the variable restores plain command-line behavior and no
# pickup marker appears.
os.unsetEnv("AL_OPTIONS")
cmd = "\"" + ALBIN + "\" \"" + CHILD + "\" 2>&1"
out = os.popen(cmd, "r")
if !out.contains("probe-ok") {
    failures += "plain run after unset broke; got: " + out + "; "
}
if out.contains("Picked up AL_OPTIONS") {
    failures += "unset variable still drew a pickup marker; got: " + out + "; "
}

fs.removeTree(SCRATCH)

assert(failures == "", failures)
<: "test_al_options_env: PASS"
