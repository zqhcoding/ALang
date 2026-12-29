#!al
# Guard: a timed-out managed child process is reclaimed together with its
# process tree, leaving no descendant behind. The descendant is a shell
# job on POSIX and a background process inside the command's job object on
# Windows, found through a marker in its command line.
import fs
import os
import path
import sys
import time

function SysExec() { return sys.executable }
function EntryDir() { return path.dirName(sys.argv[0]) }

bin = SysExec()
dir = EntryDir()
scratch = os.mkTmpDir()
real = fs.realpath(scratch)
child = scratch + "/timeout_child.al"
childSource = "import os\nimport sys\nimport time\n"
if sys.platform == "windows" {
    # The descendant is a PowerShell sleep carrying a marker in its command
    # line; the managed command itself waits a minute. The command carries
    # no quotes: cmd.exe does not read the backslash-escaped quotes a
    # command line built for a C runtime would hold.
    childSource = childSource +
                  "cmd = \"start /b T powershell -NoProfile -Command Start-Sleep 60 #alang-hb-marker & " +
                  "ping -n 60 127.0.0.1>nul\"\n" +
                  "h = os.spawnProcess(\"cmd.exe\", [\"/d\", \"/c\", cmd], {\"timeoutMs\": 300})\n" +
                  "code = h.wait()\n" +
                  "assert(code != 0, \"timed-out child must not exit cleanly\")\n"
    fs.writeFile(child, childSource)
    # True while a process whose command line carries the marker exists. The
    # pattern is joined inside the query so the query process does not match
    # itself.
    function DescendantAlive() {
        count = os.popen("powershell -NoProfile -Command \"(Get-CimInstance Win32_Process | Where-Object " +
                         "CommandLine -like ('*alang-hb-' + 'marker*')).Count\"")
        return count.trim() != "0"
    }
    assert(!DescendantAlive(), "a stale marker process exists before the run")
    rc = os.system("\"" + bin + "\" \"" + child + "\"")
    assert(rc == 0, "timeout child failed: " + str(rc))
    # The timeout ends the whole job: the marked descendant is gone.
    gone = false
    for i : range(20) {
        if !DescendantAlive() {
            gone = true
            break
        }
        time.sleep(0.5)
    }
    assert(gone, "a descendant process survived the managed-tree timeout")
    fs.removeTree(scratch)
    print("PASS os spawnProcess timeout")
    sys.exit(0)
}
pidFile = real + "/desc.pid"
fs.writeFile(child,
             childSource +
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
fs.removeTree(scratch)
print("PASS os spawnProcess timeout")
