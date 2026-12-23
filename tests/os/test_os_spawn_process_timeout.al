#!al
# Guard: a timed-out managed child process is reclaimed together with its
# process group, leaving no descendant behind.
import os
import sys
import fs
import time
import path

function SysExec() { return sys.executable }
function EntryDir() { return path.dirName(sys.argv[0]) }

if sys.platform == "windows" {
    print("SKIP os spawnProcess timeout on Windows")
} else {
    bin = SysExec()
    dir = EntryDir()
    scratch = os.mkTmpDir()
    pidFile = scratch + "/desc.pid"
    child = scratch + "/timeout_child.al"
    fs.writeFile(child,
                 "import os\nimport sys\n" +
                 "pidFile = sys.argv[1]\n" +
                 "cmd = \"sleep 30 & echo $! > \\\"\" + pidFile + \"\\\"; wait\"\n" +
                 "h = os.spawnProcess(\"/bin/sh\", [\"-c\", cmd], {\"timeoutMs\": 300})\n" +
                 "code = h.wait()\n" +
                 "assert(code != 0, \"timed-out child must not exit cleanly\")\n")
    start = time.monotonicMs()
    rc = os.system("\"" + bin + "\" \"" + child + "\" \"" + pidFile + "\"")
    elapsed = time.monotonicMs() - start
    assert(rc == 0, "timeout child failed: " + str(rc))
    assert(elapsed < 5000, "timeout supervision took too long: " + str(elapsed) + "ms")
    assert(fs.exists(pidFile), "descendant pid was not recorded")
    pid = int(fs.readFile(pidFile).trim())
    gone = false
    deadline = time.timeMs() + 3000
    while time.timeMs() < deadline {
        try {
            os.kill(pid, 0)
            time.sleep(0.05)
        } catch e : FileNotFoundError {
            gone = true
            break
        }
    }
    assert(gone, "descendant process survived managed-group timeout")
    print("PASS os spawnProcess timeout")
}
