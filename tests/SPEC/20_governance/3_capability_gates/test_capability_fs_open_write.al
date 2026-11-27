#!al
# fs.open is authorized by MODE under the gate: "w" needs fs.write even when
# the run holds only an fs.read grant (the returned handle's write methods
# carry no capability metadata of their own, so the open-time classification
# is the authorization point). A symlink root is judged by its canonical
# target: granting the link's directory does not authorize writing outside
# it through the link.
import fs
import os
import gov_util

bin = gov_util.SysExec()
dir = gov_util.EntryDir()

TARGET = "/tmp/spec_cap_open_target"
LINKDIR = "/tmp/spec_cap_open_links"
LINK = LINKDIR + "/link"

try {
    fs.removeFile(TARGET)
    fs.removeFile(LINK)
    fs.removeTree(LINKDIR)
} catch e {
    # absent fixtures: nothing to clean
}
fs.mkDir(LINKDIR, true, false)
assert(os.system("ln -sfn " + TARGET + " " + LINK) == 0, "ln setup failed")

child = dir + "/open_write_child.al"

# 1) fs.read-only grant: open("w") must be denied as fs.write.
r = os.popen(%"{bin} --permission --allow-fs-read={dir} {child} {TARGET} 2>&1")
assert(r.find("CapabilityError") >= 0 && r.find("fs.write") >= 0, %"open(w) with fs.read only must deny, got: {r}")

# 2) fs.write grant: open("w") succeeds.
r = os.popen(%"{bin} --permission --allow-fs-write=/tmp --allow-fs-read=/tmp {child} {TARGET} 2>&1")
assert(r.find("WROTE") >= 0, %"open(w) with fs.write granted must succeed, got: {r}")
assert(fs.readFile(TARGET) == "gated", "the gated write must land at the target")

# 3) a symlink root is judged by its canonical target: the grant covers the
#    link's directory only, and the write must be denied.
r = os.popen(%"{bin} --permission --allow-fs-write={LINKDIR} --allow-fs-read={LINKDIR} {child} {LINK} 2>&1")
assert(r.find("CapabilityError") >= 0 && r.find("fs.write") >= 0, %"open(w) through a link outside the grant must deny, got: {r}")
assert(!fs.exists(TARGET) || fs.readFile(TARGET) == "gated", "the denied link write must not touch the target")

# 4) the same link with a grant covering the canonical target succeeds.
r = os.popen(%"{bin} --permission --allow-fs-write=/tmp --allow-fs-read=/tmp {child} {LINK} 2>&1")
assert(r.find("WROTE") >= 0, %"open(w) through a covered link must succeed, got: {r}")

fs.removeFile(TARGET)
fs.removeFile(LINK)
fs.removeTree(LINKDIR)

<: "PASS: capability fs.open write gating"
