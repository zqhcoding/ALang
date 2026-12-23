#!al
# Child fixture: starts a long-running child process inside the sandbox,
# records its pid and keeps running until the host terminates the run.
import fs
import os
import sys
import time

h = os.spawnProcess("sleep", ["60"])
fs.writeFile(sys.argv[1], str(h.pid()))
time.sleep(30)
