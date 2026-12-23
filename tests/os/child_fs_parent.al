#!al
# Parent fixture: starts dd through the managed spawn path and reports the
# child's exit code.
import os
import sys

out = sys.argv[1]
h = os.spawnProcess("/bin/dd", ["if=/dev/zero", "of=" + out, "bs=4096", "count=10"])
print("CHILD-EXIT:" + str(h.wait()))
