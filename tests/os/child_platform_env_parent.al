#!al
# Governed parent fixture: starts the platform environment probe through
# the spawn paths that build the child environment themselves (a managed
# spawn and a shell command), so the probe sees exactly the environment a
# governed run hands to its children.
import os
import sys

bin = sys.executable
probe = sys.argv[1]
h = os.spawnProcess(bin, [probe])
print("SPAWN-EXIT:" + str(h.wait()))
print("SHELL:" + os.popen(bin + " " + probe + " 2>&1"))
print("PARENT-DONE")
