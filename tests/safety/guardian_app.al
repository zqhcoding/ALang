#!al
# Child fixture for the process guardian: starts one long-running process
# through the path named by argv[1] ("spawn" = os.spawnProcess, "shell" = a
# shell command), records that process's pid in argv[2] and then waits. The
# host kills this interpreter itself; the guardian must reclaim the recorded
# process. Mode "env" reports whether the host secret argv[3] reached the
# environment of a shell command.
import fs
import os
import sys
import time

mode = sys.argv[1]
pidFile = sys.argv[2]
if mode == "spawn" {
    # The handle must stay referenced: collecting it stops the child.
    h = os.spawnProcess("/bin/sh", ["-c", "echo $$ > " + pidFile + "; exec sleep 60"])
    h.wait()
} else if mode == "shell" {
    os.popen("/bin/sh -c 'echo $$ > " + pidFile + "; exec sleep 60' & sleep 60", "r")
} else if mode == "env" {
    listing = ""
    if sys.platform == "windows" {
        listing = os.popen("set")
    } else {
        listing = os.popen("env")
    }
    if listing.find(sys.argv[3]) >= 0 {
        print("SECRET-PRESENT")
    } else {
        print("SECRET-ABSENT")
    }
    print("GUARDIAN-ENV-DONE")
}
