#!al
# Governed parent fixture: starts the probe through every managed spawn
# path without asking for a clean environment, so the child receives
# exactly the environment the run hands to its children.
import os
import pty
import sys

bin = sys.executable
probe = sys.argv[1]
secret = sys.argv[2]
h = os.spawnProcess(bin, [probe, secret])
print("SPAWN-EXIT:" + str(h.wait()))
p = pty.spawn([bin, probe, secret], 24, 80)
out = ""
for i : range(50) {
    out = out + p.read(200)
    if out.find("ENV-PROBE-DONE") >= 0 {
        break
    }
}
print("PTY:" + out)
p.close()
print("PARENT-DONE")
