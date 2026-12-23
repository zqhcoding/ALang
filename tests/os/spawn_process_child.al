#!al
import os
import sys
import fs
out = sys.argv[1]
h = os.spawnProcess("/bin/sh", ["-c", "echo $ONLY_VAR; pwd > \"" + out + "\""],
                    {"env": {"ONLY_VAR": "ok"}, "clearEnv": true, "cwd": "/tmp"})
assert(h.wait() == 0, "spawnProcess child failed")
