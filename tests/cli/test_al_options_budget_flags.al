#!al
# Guard: the AL_OPTIONS environment channel accepts exactly the options the
# tree calls control options. --max-heap is in kControlOptionNames and the
# rejection message itself advertises --max-* / --capability-scan as
# accepted, yet the channel rejects --max-heap with exit(1) before the
# script runs (observed 2026-11-25): a host exporting a budget through the
# channel bricks every interpreter invocation. Contract pinned: a budget
# picked up from AL_OPTIONS applies (or at least does not abort) and the
# script still runs.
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

SCRATCH = "/tmp/alang_cli_aloptions_budget_guard"
CHILD = SCRATCH + "/child.al"

if fs.exists(SCRATCH) {
    fs.removeTree(SCRATCH)
}
fs.mkDir(SCRATCH)
fs.writeFile(CHILD, "<: \"budget-child-ok\\n\"\n")

os.setEnv("AL_OPTIONS", "--max-heap=1073741824")
out = os.popen("\"" + ALBIN + "\" \"" + CHILD + "\" 2>&1", "r")
rc = os.system("\"" + ALBIN + "\" \"" + CHILD + "\" > " + DEVNULL + " 2>&1")
os.setEnv("AL_OPTIONS", "")

assert(out.contains("budget-child-ok"),
       %"AL_OPTIONS=--max-heap (a whitelisted control option) must run the script; got rc={rc} out: {out}")
assert(rc == 0, %"AL_OPTIONS=--max-heap must not abort the invocation; rc={rc}")
<: "PASS al_options budget guard\n"
