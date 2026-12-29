#!al
# Child fixture: starts a long-running child process, records its pid and
# then keeps running until the host terminates the run.
import fs
import os
import sys
import time

h = void
if sys.platform == "windows" {
    h = os.spawnProcess("cmd.exe", ["/d", "/c", "ping -n 120 127.0.0.1 > nul"])
} else {
    h = os.spawnProcess("sleep", ["60"])
}
fs.writeFile(sys.argv[1], str(h.pid()))
time.sleep(30)
