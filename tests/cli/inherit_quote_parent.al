#!al
# Governed parent fixture: starts the nested interpreter the ordinary way, so
# the nested run takes its policy from the inherited channel alone.
import os
import sys

h = os.spawnProcess(sys.executable, [sys.argv[1], sys.argv[2], sys.argv[3], sys.argv[4]])
print("NESTED-RC:" + str(h.wait()))
