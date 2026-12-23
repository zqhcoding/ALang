#!al
# Child for the hard-timeout reclamation check: starts a long-running child
# process, records its pid, then keeps running until the host terminates it.
import fs
import os
import sys
import time

h = os.spawnProcess("sleep", ["60"])
fs.writeFile(sys.argv[1], str(h.pid()))
time.sleep(30)
