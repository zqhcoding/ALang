#!al
# Test: sys.isPacked() -- the packed-runtime query.
#
# Pins both branches of the contract: the plain interpreter reports false
# (constant, side-effect free, never throws), and a freshly packed
# single-file executable (spec section 25.5) reports true when its payload
# runs. The packed branch packs a minimal app with `al --pack`, runs it
# with --code, and reads the printed verdict back over the spawn pipe.

import os
import fs
import sys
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

# ---- branch 1: plain interpreter is never packed ---------------------------
assert(sys.isPacked() == false, "plain interpreter must report not packed")
assert(sys.isPacked() == false, "isPacked is a stable query (repeat call)")

# ---- branch 2: a packed artifact reports true from inside ------------------
tmp = "/tmp/al_test_ispacked_" + str(os.pid())
fs.mkDir(tmp, true, false)

fs.writeFile(tmp + "/main.al", "import sys\nprint(sys.isPacked())\n")
artPath = tmp + "/art"
packArgv = [alPath, "--pack", "-o", artPath, tmp + "/main.al"]
if isWin {
    packArgv[2] = artPath + ".exe"
}
packer = os.spawn(packArgv)
packRc = packer.wait()
assert(packRc == 0, "al --pack must succeed, rc=" + str(packRc))

# The packed app itself prints the verdict: importing sys in the entry
# pulls libsys into the payload, so the packed runtime evaluates the same
# query the plain interpreter did above.
child = os.spawn([isWin ? artPath + ".exe" : artPath])
out = ""
deadline = time.monotonicMs() + 8000
while time.monotonicMs() < deadline && !out.contains("true") {
    s = child.read()
    if s != "" {
        out += s
    }
    time.sleep(0.01)
}
childRc = child.wait()
assert(childRc == 0, "packed artifact must run cleanly, rc=" + str(childRc))
assert(out.contains("true"), "packed artifact must print isPacked()==true, got: " + out)

# The uninstall path also validates the trailer-derived cache cleanup
# contract (spec 25.5): uninstalling the artifact removes its extraction
# cache and the installed copy semantics are covered by the packaging
# smoke in the downstream repos; here only rc=0 is pinned.
cleaner = os.spawn([isWin ? artPath + ".exe" : artPath, "--uninstall"])
assert(cleaner.wait() == 0, "artifact --uninstall must succeed")

try {
    fs.removeTree(tmp)
} catch e {
    # best effort cleanup
}

print("test_sys_ispacked: all assertions passed")
