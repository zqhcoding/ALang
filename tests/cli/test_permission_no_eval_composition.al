#!al
# Guard: --permission composes with --no-eval as DENY + DENY, not as an
# accidental open of every other door. The --no-* family is documented to
# override grants and unconditional denials win; when the gate is enabled
# explicitly, --no-eval must only add the Eval denial. Observed (2026-11-25):
# under `--permission --no-eval` a gated fs read that --permission alone
# refuses runs through (rc=0) - the flag combination silently disables the
# whole capability gate (fail-open), the same harm shape as the closed
# misplaced-flag ticket. Contract pinned: the child run denies fs.read.
import os
import fs
import sys

ALBIN = void

if sys.platform == "windows" {
    ALBIN = os.getEnv("AL_BIN", "output\\bin\\al.exe")
} else {
    ALBIN = os.getEnv("AL_BIN", "output/bin/al")
}

SCRATCH = "/tmp/alang_cli_perm_noeval_guard"
CHILD = SCRATCH + "/child.al"
PROBE = SCRATCH + "/probe.txt"

if fs.exists(SCRATCH) {
    fs.removeTree(SCRATCH)
}
fs.mkDir(SCRATCH)
fs.writeFile(PROBE, "probe-ok")
fs.writeFile(CHILD, "import fs\n<: fs.readFile(\"" + PROBE + "\")\n")

# Baseline: the gate alone denies the read.
out = os.popen("\"" + ALBIN + "\" --permission \"" + CHILD + "\" 2>&1", "r")
assert(out.contains("CapabilityError"), %"gate baseline lost: --permission did not deny fs.read; got: {out}")

# The composition under audit: --permission --no-eval must still deny.
out2 = os.popen("\"" + ALBIN + "\" --permission --no-eval \"" + CHILD + "\" 2>&1", "r")
if out2.contains("probe-ok") {
    assert(false, %"--permission --no-eval ran the gated read (fail-open composition): {out2}")
}
assert(out2.contains("CapabilityError"),
       %"--permission --no-eval must deny fs.read via the gate; got: {out2}")

# Solo --no-eval keeps its documented shape: the fs surface is not gated
# when the gate was never enabled.
out3 = os.popen("\"" + ALBIN + "\" --no-eval \"" + CHILD + "\" 2>&1", "r")
assert(out3.contains("probe-ok"), %"--no-eval solo must keep resource gates open; got: {out3}")

<: "PASS permission no-eval composition guard\n"
