#!al
# Shutdown with live watches: a program that exits while watches are
# registered and a waiter is parked must terminate cleanly (exit code 0).
# The fs module's shutdown sweep stops every watch and wakes parked waiters;
# the detached watcher threads close their OS resources without touching VM
# state afterwards. The suite treats a nonzero exit as failure, so this file
# is its own guard.

import fs
import os
import time

base = "/tmp/al_fs_watch_shutdown_" + str(time.timeNs())
fs.mkDir(base)

wid = fs.watch(base)
wid2 = fs.watch([base])
h = co (function() { return fs.waitChange([wid, wid2], 60000) })()

# Leave everything live: the watch registration, the parked waiter and the
# timeout timer all race the shutdown sweep at exit.
print("watches live, exiting")

# removeTree is skipped on purpose: the exit path must not require any
# special-order cleanup of watch state.
