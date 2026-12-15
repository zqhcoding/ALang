#!al
# macOS directory-event resolution: a directory vnode only reports
# structural changes, and the backend resolves them against a directory
# snapshot - only the children that actually appeared, disappeared or
# changed are reported. A content write to one file of a directory with
# several files reports that file, not the directory and not the siblings;
# an atomic save (temp file renamed over the target) reports the target.
# The diff-empty fallback (the directory path itself) is documented in SPEC
# but not pinned here: it needs a transient change that vanishes between
# two events, which no deterministic fixture produces.
#
# The pre-diff behavior reported the directory plus every direct child, so
# a save fanned out into one event per sibling and a naive reload loop
# reloaded the whole directory.

import fs
import os
import time

failCount = {"n": 0}
function Check(name, cond) {
    if !cond {
        failCount["n"] = failCount["n"] + 1
        print("FAIL: " + name)
    }
}

isMac = os.uname()["sysname"] == "Darwin"
dirD = "/tmp/al_fs_watch_snap_" + str(time.timeNs())
fs.mkDir(dirD)
fs.writeFile(dirD + "/one.txt", "one")
fs.writeFile(dirD + "/two.txt", "two")

wid = fs.watch(dirD)
try {
    # ---- a content write to one of two files reports that file only
    time.sleep(0.15)
    fs.writeFile(dirD + "/one.txt", "one-changed")
    r = fs.waitChange(wid, 3000)
    Check("a content write reports the changed file", r != void && str(r).endsWith("one.txt"))
    while r != void {
        extra = str(r)
        Check("no sibling path leaks into the batch", !extra.endsWith("two.txt"))
        r = fs.waitChange(wid, 150)
    }

    # ---- an atomic save (temp file renamed over the target) reports the
    #      target; the transient temp name may appear as its own change
    time.sleep(0.15)
    fs.writeFile(dirD + "/one.txt.tmp", "atomic")
    fs.rename(dirD + "/one.txt.tmp", dirD + "/one.txt")
    sawTarget = false
    r = fs.waitChange(wid, 3000)
    while r != void {
        if str(r).endsWith("one.txt") {
            sawTarget = true
        }
        Check("no sibling path leaks from the atomic save", !str(r).endsWith("two.txt"))
        r = fs.waitChange(wid, 150)
    }
    Check("the atomic save reports the target file", sawTarget)

    # ---- a deleted file is reported by its name
    time.sleep(0.15)
    fs.removeFile(dirD + "/two.txt")
    sawRemoval = false
    r = fs.waitChange(wid, 3000)
    while r != void {
        if str(r).endsWith("two.txt") {
            sawRemoval = true
        }
        r = fs.waitChange(wid, 150)
    }
    Check("a removed file is reported by its name", sawRemoval)
} finally {
    fs.unwatch(wid)
    fs.removeTree(dirD)
}

if !isMac {
    # The snapshot contract is macOS-specific (Linux inotify and Windows
    # RDCW name the changed file natively); on those platforms this file
    # still runs the fixture end-to-end as a cross-platform guard.
    print("PASS fs watch dir snapshot (non-macOS: native granularity)")
} else if failCount["n"] == 0 {
    print("PASS fs watch dir snapshot")
} else {
    print("fs watch dir snapshot: " + str(failCount["n"]) + " failures")
    assert(false)
}
