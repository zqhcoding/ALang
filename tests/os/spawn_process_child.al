#!al
import os
import sys

out = sys.argv[1]
h = void
if sys.platform == "windows" {
    # cmd.exe receives the arguments through a command line it parses
    # itself, so the output path stays free of quotes: it is relative to
    # the working directory the option sets.
    h = os.spawnProcess("cmd.exe", ["/d", "/c", "echo %ONLY_VAR% & cd > " + out],
                        {"env": {"ONLY_VAR": "ok"}, "clearEnv": true, "cwd": os.tmpDir()})
} else {
    h = os.spawnProcess("/bin/sh", ["-c", "echo $ONLY_VAR; pwd > \"" + out + "\""],
                        {"env": {"ONLY_VAR": "ok"}, "clearEnv": true, "cwd": "/tmp"})
}
assert(h.wait() == 0, "spawnProcess child failed")
