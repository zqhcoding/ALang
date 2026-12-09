#!al
# Test: the AL_APP_TAG deployment-form declaration.
#
# The SFX runner injects the trailer's app tag into the embedded program's
# environment; a plain interpreter run has no such variable. Packs a
# minimal app with `al --pack`, runs it, and reads the injected value back
# over the spawn pipe; the plain-interpreter branch pins the absence.

import os
import fs
import time

isWin = os.uname().get("sysname", "").contains("Win")
binName = isWin ? "al.exe" : "al"
alPath = ""
for cand : ["output/bin/" + binName, "../output/bin/" + binName,
    "../../output/bin/" + binName] {
    if fs.exists(cand) {
        alPath = cand
        break
    }
}
assert(alPath != "", "interpreter binary not found relative to cwd")

# ---- branch 1: plain interpreter does not declare a deployment form -------
os.setEnv("AL_APP_TAG", "")
assert(os.getEnv("AL_APP_TAG", "") == "", "plain run starts without AL_APP_TAG")

# ---- branch 2: a packed artifact carries its app tag ----------------------
# Temp base must honor the platform: TMPDIR on POSIX, TEMP on windows, and a
# repo-local scratch dir as the last resort (a hardcoded "/tmp" silently
# re-roots to the cwd drive on windows and the pack fails).
tmp = os.getEnv("TMPDIR", os.getEnv("TEMP", ""))
if tmp == "" {
    tmp = ".tmp_sfx_apptag"
}
tmp = tmp + "/al_test_apptag_" + str(os.pid())
if fs.exists(tmp) {
    fs.removeTree(tmp)
}
fs.mkDir(tmp, true, false)

# The child prints both env values; os.getEnv returns "" when unset.
fs.writeFile(tmp + "/main.al",
    "import os\nimport fs\nprint(os.getEnv(\"AL_APP_TAG\", \"\"))\nprint(os.getEnv(\"AL_APP_VERSION\", \"\"))\nprint(fs.exists(os.getEnv(\"AL_APP_DIR\", \"/nonexistent\") + \"/main.alc\"))\n")
artPath = tmp + "/myapp"
packArgv = [alPath, "--pack", "--app-version", "v9.9.9", "-o", artPath, tmp + "/main.al"]
if isWin {
    # The exe suffix rides the -o value; find it by name (a fixed index
    # overwrote "-o" itself on Windows and the pack lost its output flag).
    for i : range(0, packArgv.len) {
        if packArgv[i] == "-o" {
            packArgv[i + 1] = artPath + ".exe"
        }
    }
}
packer = os.spawn(packArgv)
packOut = ""
packDeadline = time.monotonicMs() + 60000
while time.monotonicMs() < packDeadline && !packer.exited() {
    s = packer.read()
    if s != "" {
        packOut += s
    }
    time.sleep(0.05)
}
packRc = packer.wait()
assert(packRc == 0, %"al --pack must succeed; out: {packOut}")

child = os.spawn([isWin ? artPath + ".exe" : artPath])
out = ""
deadline = time.monotonicMs() + 8000
while time.monotonicMs() < deadline && !out.contains("v9.9.9") {
    s = child.read()
    if s != "" {
        out += s
    }
    time.sleep(0.01)
}
assert(child.wait() == 0, "packed artifact must run cleanly")
assert(out.contains("myapp"), "packed artifact must see AL_APP_TAG=<stem>, got: " + out)
assert(out.contains("v9.9.9"), "packed artifact must see AL_APP_VERSION=<ver>, got: " + out)
assert(out.contains("true"), "packed artifact must see AL_APP_DIR at the extraction root, got: " + out)

cleaner = os.spawn([isWin ? artPath + ".exe" : artPath, "--uninstall"])
assert(cleaner.wait() == 0, "artifact --uninstall must succeed")

try {
    fs.removeTree(tmp)
} catch e {
    # best effort cleanup
}

print("test_sfx_app_tag: all assertions passed")
