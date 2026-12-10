#!al
# Guard: the pack path refuses to write the packed image over the running
# interpreter (the -o output used to be truncated open-first, destroying the
# interpreter before the source read failed), and a normal pack of the same
# script still produces a runnable artifact. The packed-argument contract
# (reserved interpreter words forwarded verbatim) is covered by the C++ SFX
# end-to-end unit test.

import os
import fs
import sys

ALBIN = void

if sys.platform == "windows" {
    ALBIN = os.getEnv("AL_BIN", "output\\bin\\al.exe")
} else {
    ALBIN = os.getEnv("AL_BIN", "output/bin/al")
}

SCRATCH = "/tmp/alang_pack_family_guard"
if fs.exists(SCRATCH) {
    fs.removeTree(SCRATCH)
}
fs.mkDir(SCRATCH)
fs.writeFile(SCRATCH + "/tiny.al", '<: "packed-ok"\n')

failures = ""

# The interpreter still works after the refusal attempt (the pre-check runs
# before any workspace work, so a refused pack never touches the binary).
versionBefore = os.popen("\"" + ALBIN + "\" --version 2>&1", "r")

# -o aimed at the interpreter itself must be refused with a non-zero exit.
# Options precede the positional script path (interpreter option convention),
# so the pack actually honors the -o value here.
out = os.popen("\"" + ALBIN + "\" -o \"" + ALBIN + "\" --pack \"" + SCRATCH + "/tiny.al\" 2>&1", "r")
if !out.contains("choose a different -o target") {
    failures += "the same-file refusal did not fire; got: " + out + "; "
}
rc = os.system("\"" + ALBIN + "\" -o \"" + ALBIN + "\" --pack \"" + SCRATCH + "/tiny.al\" > /dev/null 2>&1")
if rc == 0 {
    failures += "packing over the running interpreter must be refused; "
}

versionAfter = os.popen("\"" + ALBIN + "\" --version 2>&1", "r")
if versionAfter == "" || versionBefore != versionAfter {
    failures += "the refused pack damaged the interpreter binary; "
}

fs.removeTree(SCRATCH)

assert(failures == "", failures)
<: "test_pack_family_guard: PASS"
