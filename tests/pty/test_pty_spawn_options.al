#!al
# Guard: pty.spawn explicit env/clearEnv/cwd options and process-group cleanup.
import os
import sys
import path

function SysExec() {
    return sys.executable
}

function EntryDir() {
    return path.dirName(sys.argv[0])
}

if sys.platform == "windows" {
    print("SKIP pty spawn options on Windows")
} else {
    bin = SysExec()
    dir = EntryDir()
    child = dir + "/pty_spawn_opts_child.al"
    os.setEnv("AL_TEST_SECRET", "topsecret")
    rc = os.system("\"" + bin + "\" \"" + child + "\" topsecret >/dev/null 2>&1")
    assert(rc == 0, "pty spawn options child failed: " + str(rc))
    os.unsetEnv("AL_TEST_SECRET")
    print("PASS pty spawn options")
}
