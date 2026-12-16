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
import path
import sys
import time

if sys.argv.len == 3 && sys.argv[1] == "write-fixture" {
    fs.writeFile(sys.argv[2], "one")
    exit(0)
}
scriptPath = fs.realpath(sys.argv[0])
watchDir = path.dirName(scriptPath) + "/watch_guard_" + str(time.timeNs())
fs.mkDir(watchDir)

# ---- 1. A change arriving while a waiter is parked wakes it with the path.
wid = fs.watch(watchDir)
function Waiter(id, ms) {
    return fs.waitChange(id, ms)
}
h = co Waiter(wid, 5000)
time.sleep(0.15)
writer = os.spawn([sys.executable, scriptPath, "write-fixture", watchDir + "/created.txt"])
r = h.wait(5000)
assert(writer.wait() == 0, "the writer process exits successfully")
assert(r != void, "a file created by another process wakes the parked waiter")
assert(fs.realpath(r) == fs.realpath(watchDir + "/created.txt"), "the event carries the changed file path, got " + str(r))
while fs.waitChange(wid, 100) != void {
}

# ---- 2. A content write to an existing file fires a change event.
h = co Waiter(wid, 5000)
time.sleep(0.15)
fs.writeFile(watchDir + "/created.txt", "two")
r = h.wait(5000)
assert(r != void, "a content write to an existing file fires a change event")
assert(str(r).endsWith("created.txt"), "the content event names the file, got " + str(r))
while fs.waitChange(wid, 100) != void {
}

# ---- 3. Paths arriving with no waiter parked are handed to the next
#         waitChange immediately.
fs.writeFile(watchDir + "/early.txt", "early")
earlyPath = fs.realpath(watchDir + "/early.txt")
deadline = time.monotonicMs() + 2000
r = void
while time.monotonicMs() < deadline {
    r = fs.waitChange(wid, 100)
    if r != void && fs.realpath(r) == earlyPath {
        break
    }
}
assert(r != void && fs.realpath(r) == earlyPath, "the queue delivers the early file, got " + str(r))

# ---- 4. A timeout wakes the parked waiter with void. First drain the rest
#         of the batch: one write can produce multiple OS notifications.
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

# ---- 7. Watches coexist: a second watch registers alongside the first.
wid = fs.watch(watchDir)
wid2 = fs.watch(watchDir)
assert(wid2 != wid, "each watch carries its own id")
fs.unwatch(wid)
fs.unwatch(wid2)

fs.removeTree(watchDir)
<: "PASS fs watch wait"
