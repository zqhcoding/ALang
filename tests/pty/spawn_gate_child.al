#!al
# Child fixture: one pty.spawn of a shell echo, so a gated parent run can
# observe the run.spawn decision on the pty spawn path.
import pty
import sys

p = pty.spawn(["/bin/echo", "gate-pty-probe"])
print("SPAWNED")
p.close()
