#!al
# SPEC 13.1.13: AL_MODULE_PATH is a list of extra search directories -
# colon-separated on POSIX, semicolon-separated on Windows; empty
# entries are skipped and the directories are searched in order, the
# first match wins. The parent injects a two-entry value (leading and
# doubled separators included) and spawns a child interpreter whose
# fixture imports resolve through the variable only.

import os
import sys
import path
import fs
import time

isWin = os.uname().get("sysname", "").contains("Win")
sep = isWin ? ";" : ":"
binName = isWin ? "al.exe" : "al"

here = path.dirName(sys.argv[0])
alPath = path.resolve(path.join(here, "..", "..", "..", "..", "..", "output", "bin", binName))
assert(fs.exists(alPath), "al runtime not found at " + alPath)

dirA = path.resolve(path.join(here, "mpath_a"))
dirB = path.resolve(path.join(here, "mpath_b"))
assert(fs.exists(path.join(dirA, "envmod.al")), "fixture mpath_a/envmod.al missing")
assert(fs.exists(path.join(dirB, "envmod.al")), "fixture mpath_b/envmod.al missing")
assert(fs.exists(path.join(dirB, "envother.al")), "fixture mpath_b/envother.al missing")

os.setEnv("AL_MODULE_PATH", sep + dirA + sep + sep + dirB)

child = path.resolve(path.join(here, "mpath_child", "child.al"))
p = os.spawn([alPath, child])

out = ""
deadline = time.monotonicMs() + 15000
while time.monotonicMs() < deadline && !out.contains("SPEC_MPATH_OK") {
  s = p.read()
  if s != "" {
    out += s
  }
  time.sleep(0.01)
}
code = p.wait()

assert(code == 0, "child run failed (exit " + str(code) + "): " + out)
assert(out.contains("SPEC_MPATH_OK"), "child marker missing: " + out)
