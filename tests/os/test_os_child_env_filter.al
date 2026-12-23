#!al
# Guard: under an enforcing capability policy a managed child inherits only
# the host variables the run may read; a variable the policy grants is
# inherited, and a run without a policy keeps the full inheritance. The
# os.spawnProcess and pty.spawn paths behave the same.
import os
import sys
import path

function SysExec() { return sys.executable }
function EntryDir() { return path.dirName(sys.argv[0]) }

function RunParent(flags, secret) {
    bin = SysExec()
    dir = EntryDir()
    os.setEnv("AL_PROC_SECRET", secret)
    out = os.popen("\"" + bin + "\" " + flags + " \"" + dir + "/child_env_parent.al\" \"" + dir +
                   "/child_env_probe.al\" " + secret + " 2>&1")
    os.unsetEnv("AL_PROC_SECRET")
    return out
}

if sys.platform == "windows" {
    print("SKIP os child env filter on Windows")
} else {
    secret = "do-not-leak-7f3a"
    denied = RunParent("--permission --allow-run", secret)
    assert(denied.find("PARENT-DONE") >= 0, "governed parent did not finish: " + denied)
    assert(denied.find(secret) < 0, "a governed child inherited a withheld host variable: " + denied)
    assert(denied.find("SECRET-ABSENT") >= 0, "the spawnProcess probe did not report: " + denied)

    granted = RunParent("--permission --allow-run --allow-env=AL_PROC_SECRET", secret)
    assert(granted.find("PARENT-DONE") >= 0, "governed parent did not finish: " + granted)
    assert(granted.find("SECRET-PRESENT") >= 0, "a granted host variable must reach the child: " + granted)

    plain = RunParent("", secret)
    assert(plain.find("PARENT-DONE") >= 0, "plain parent did not finish: " + plain)
    assert(plain.find("SECRET-PRESENT") >= 0, "a run without a policy keeps full inheritance: " + plain)
    print("PASS os child env filter")
}
