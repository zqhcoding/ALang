#!al
# Test: AL_MODULE_PATH accepts multiple search directories.
#
# The loader splits the value on ':' (POSIX) / ';' (Windows) - the same
# convention sys.path documents - skips empty entries and searches the
# directories in order, first match wins. The parent injects a two-entry
# value (leading and doubled separators included) and spawns a child
# interpreter whose fixture imports resolve through the variable only.

import os
import sys
import path
import fs
import time

isWin = os.uname().get("sysname", "").contains("Win")
sep = isWin ? ";" : ":"
binName = isWin ? "al.exe" : "al"

here = path.dirName(sys.argv[0])
alPath = path.resolve(path.join(here, "..", "..", "output", "bin", binName))
assert(fs.exists(alPath), "al runtime not found at " + alPath)

dirA = path.resolve(path.join(here, "modules", "mpath_a"))
dirB = path.resolve(path.join(here, "modules", "mpath_b"))
assert(fs.exists(path.join(dirA, "modA.al")), "fixture modA.al missing")
assert(fs.exists(path.join(dirB, "modB.al")), "fixture modB.al missing")

# Leading and doubled separators produce empty entries: they must be skipped.
os.setEnv("AL_MODULE_PATH", sep + dirA + sep + sep + dirB)

child = path.resolve(path.join(here, "modules", "mpath_child", "child.al"))
p = os.spawn([alPath, child, dirA, dirB])

out = ""
deadline = time.monotonicMs() + 15000
while time.monotonicMs() < deadline && !out.contains("MPATH_CHILD_OK") {
  s = p.read()
  if s != "" {
    out += s
  }
  time.sleep(0.01)
}
code = p.wait()

assert(code == 0, "child run failed (exit " + str(code) + "): " + out)
assert(out.contains("MPATH_CHILD_OK"), "child marker missing: " + out)

<: "PASS: AL_MODULE_PATH multi-path\n"
