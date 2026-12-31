#!al
# Guard: a child of a governed run on Windows receives the host variables
# the platform itself needs, whatever the run's env.read rules say. The
# Windows shell derives the location of ProgramData from SystemDrive; a
# child started without it resolves that location to the literal text
# "%SystemDrive%\ProgramData" and writes a directory of that name under
# its working directory.
import os
import path
import sys

function Main() {
    bin = sys.executable
    dir = path.dirName(sys.argv[0])
    parent = "\"" + dir + "/child_platform_env_parent.al\""
    probe = "\"" + dir + "/child_platform_env_probe.al\""
    out = os.popen("\"" + bin + "\" --permission --allow-run " + parent + " " + probe + " 2>&1")
    assert(out.find("PARENT-DONE") >= 0, "the governed parent did not finish: " + out)
    assert(out.find("SYSTEMROOT-ABSENT") < 0, "a governed child lost SystemRoot: " + out)
    assert(out.find("SYSTEMDRIVE-ABSENT") < 0, "a governed child lost SystemDrive: " + out)
    print("PASS os child platform env")
}

if sys.platform != "windows" {
    print("SKIP os child platform env outside Windows")
} else {
    Main()
}
