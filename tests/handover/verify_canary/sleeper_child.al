#!al
# Child for the hard-timeout reclamation check: starts a long-running child
# process, records its pid, then keeps running until the host terminates it.
import fs
import os
import path
import sys
import time

h = void
if sys.platform == "windows" {
    h = os.spawnProcess(sys.executable, [path.dirName(sys.argv[0]) + "/sleeper_leaf.al"])
} else {
    h = os.spawnProcess("sleep", ["60"])
}
fs.writeFile(sys.argv[1], str(h.pid()))
time.sleep(30)
