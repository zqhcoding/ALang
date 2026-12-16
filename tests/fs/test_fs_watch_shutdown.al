#!al
# Shutdown with live watches: a program that exits while watches are
# registered and a waiter is parked must terminate cleanly (exit code 0).
# The fs module's shutdown sweep stops every watch and wakes parked waiters;
# the detached watcher threads close their OS resources without touching VM
# state afterwards. The parent removes the fixture after the child exits.

import fs
import os
import path
import sys
import time

if sys.argv.len == 3 && sys.argv[1] == "watch-child" {
    base = sys.argv[2]
    wid = fs.watch(base)
    wid2 = fs.watch([base])
    h = co (function() { return fs.waitChange([wid, wid2], 60000) })()
    time.sleep(0.1)
    exit(0)
}

scriptPath = fs.realpath(sys.argv[0])
base = path.join(path.dirName(scriptPath), "watch_shutdown_" + str(time.timeNs()))
fs.mkDir(base)
try {
    child = os.spawn([sys.executable, scriptPath, "watch-child", base])
    assert(child.wait() == 0, "a process with live watches and a parked waiter must exit cleanly")
} finally {
    fs.removeTree(base)
}
