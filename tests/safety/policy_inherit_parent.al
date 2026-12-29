#!al
# Governed parent fixture: starts the nested interpreter through a shell
# command and through a clean-environment spawn, handing it the extra
# command-line options chosen by the driver ("-" for none). Both starts
# carry the run's file-size quota as an OS limit, so the nested interpreter
# must not write a bytecode cache of its own: the cache file is larger than
# the test quota.
import os
import sys

bin = sys.executable
child = sys.argv[1]
probe = sys.argv[2]
outFile = sys.argv[3]
extra = sys.argv[4]
if extra == "-" {
    extra = ""
}
print("SHELL:" + os.popen(bin + " " + extra + " --bytecode-cache=disable " + child + " " + probe + " " + outFile +
                         " 2>&1"))
nestedArgs = ["--bytecode-cache=disable", child, probe, outFile]
if extra != "" {
    nestedArgs = extra.split(" ") + nestedArgs
}
h = os.spawnProcess(bin, nestedArgs, {"clearEnv": true, "env": {"PATH": "/usr/bin:/bin"}})
print("CLEANENV-EXIT:" + str(h.wait()))
