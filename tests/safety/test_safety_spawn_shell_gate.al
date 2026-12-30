#!al
# Guard: an explicit shell option on os.spawnProcess or pty.spawn runs the
# command through the shell, so the executable rules must admit the shell
# as well as the named program. Admitting only the program denies the spawn
# before any process starts; admitting the shell lets it through.
import os
import path
import sys

bin = sys.executable
dir = path.dirName(sys.argv[0])
probe = dir + "/spawn_shell_probe.al"
shellRule = "sh"
if sys.platform == "windows" {
    shellRule = "cmd"
}

function Run(flags, mode) {
    return os.popen("\"" + bin + "\" --permission " + flags + " \"" + probe + "\" " + mode + " 2>&1")
}

for mode : ["proc", "pty"] {
    denied = Run("--allow-run=echo", mode)
    assert(denied.find("DENIED") >= 0, "the shell ran without an executable rule (" + mode + "): " + denied)
    assert(denied.find("SPAWNED") < 0, "a spawn through an unadmitted shell started (" + mode + "): " + denied)
    allowed = Run("--allow-run=echo --allow-run=" + shellRule, mode)
    assert(allowed.find("SPAWNED") >= 0, "an admitted shell must run the command (" + mode + "): " + allowed)
}
print("PASS safety spawn shell gate")
