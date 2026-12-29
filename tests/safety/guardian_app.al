#!al
# Child fixture for the process guardian: starts one long-running process
# through os.spawnProcess, records its pid in argv[2] and then waits. The
# host kills this interpreter itself; the guardian must reclaim the recorded
# process.
import fs
import os
import sys
import time

pidFile = sys.argv[2]
# The handle must stay referenced: collecting it stops the child.
h = os.spawnProcess("/bin/sh", ["-c", "echo $$ > " + pidFile + "; exec sleep 60"])
h.wait()
