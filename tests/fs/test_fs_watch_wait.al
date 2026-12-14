#!al
# fs.watch / fs.waitChange / fs.unwatch: in-process file-change notification.
# A watch registers a directory tree with the OS notification backend
# (inotify on Linux, kqueue on macOS, ReadDirectoryChangesW on Windows -
# never polling); fs.waitChange parks the calling coroutine and is resumed on
# the VM thread with the change path. Paths arriving with no waiter parked
# are handed to the next waitChange immediately; a timeout or an unwatch
# wakes the parked waiter with void.

import fs
import os
import time

isWin = os.uname()["sysname"] == "Windows"
watchDir = void
if isWin {
    watchDir = str(os.getEnv("TEMP")) + "\\al_fs_watch_guard_" + str(time.timeNs())
} else {
    watchDir = "/tmp/al_fs_watch_guard_" + str(time.timeNs())
}
fs.mkDir(watchDir)

# ---- 1. A change arriving while a waiter is parked wakes it with the path.
wid = fs.watch(watchDir)
function Waiter(id, ms) {
    return fs.waitChange(id, ms)
}
h = co Waiter(wid, 5000)
time.sleep(0.15)
fs.writeFile(watchDir + "/created.txt", "one")
r = h.wait(5000)
assert(r != void, "a created file wakes the parked waiter")
assert(str(r).startsWith(watchDir), "the event carries the changed path, got " + str(r))
# macOS kqueue reports a structural change as the directory path (with the
# direct children enumerated in the same batch); Linux inotify and Windows
# RDCW name the changed file directly. The path is inside the watched tree
# on every platform.
if str(r).endsWith("created.txt") {
    <: "event names the file (Linux/Windows form)"
} else {
    <: "event names the directory (macOS kqueue form)"
}

# ---- 2. A content write to an existing file fires a change event.
h = co Waiter(wid, 5000)
time.sleep(0.15)
fs.writeFile(watchDir + "/created.txt", "two")
r = h.wait(5000)
assert(r != void, "a content write to an existing file fires a change event")
assert(str(r).endsWith("created.txt"), "the content event names the file, got " + str(r))

# ---- 3. Paths arriving with no waiter parked are handed to the next
#         waitChange immediately.
fs.writeFile(watchDir + "/early.txt", "early")
r = fs.waitChange(wid, 2000)
assert(r != void, "a path that arrived before the wait is returned immediately")
assert(str(r).startsWith(watchDir), "the queued path is inside the watch tree, got " + str(r))

# ---- 4. A timeout wakes the parked waiter with void. First drain the rest
#         of the batch: a structural change reports the directory and its
#         children as separate events.
r = fs.waitChange(wid, 100)
while r != void {
    r = fs.waitChange(wid, 100)
}
h = co Waiter(wid, 250)
r = h.wait(5000)
assert(r == void, "an idle watch times out with void, got " + str(r))

# ---- 5. unwatch wakes a parked waiter with void.
h = co Waiter(wid, 5000)
time.sleep(0.15)
ok = fs.unwatch(wid)
assert(ok == true, "unwatch returns true for a live watch")
r = h.wait(5000)
assert(r == void, "unwatch wakes the parked waiter with void, got " + str(r))

# ---- 6. Unknown ids.
assert(fs.unwatch(wid) == false, "unwatch of an unknown id returns false")
errored = false
try {
    r = fs.waitChange(wid, 100)
} catch e {
    errored = true
}
assert(errored, "waitChange of an unknown id raises OSError")

# ---- 7. A second watch while one is active raises OSError.
wid = fs.watch(watchDir)
errored = false
try {
    w2 = fs.watch(watchDir)
} catch e {
    errored = true
}
assert(errored, "a second watch while one is active raises OSError")
fs.unwatch(wid)

fs.removeTree(watchDir)
<: "PASS fs watch wait"
