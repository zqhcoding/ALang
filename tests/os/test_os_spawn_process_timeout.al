#!al
# Guard: a timed-out managed child process is reclaimed together with its
# process tree, leaving no descendant behind. The descendant is a shell
# job on POSIX and a background process inside the command's job object on
# Windows, where a heartbeat file proves it stopped.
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
    # The descendant appends to the heartbeat file twice a second; the
    # managed command itself waits a minute.
    childSource = childSource +
                  "hb = sys.argv[1]\n" +
                  "q = chr(34)\n" +
                  "cmd = \"start /b \" + q + q + \" cmd /c \" + q + \"for /l %i in () do @(echo x>>\" + q + hb + q +" +
                  "\"&ping -n 2 127.0.0.1>nul)\" + q + \" & ping -n 60 127.0.0.1>nul\"\n" +
                  "h = os.spawnProcess(\"cmd.exe\", [\"/d\", \"/c\", cmd], {\"timeoutMs\": 300})\n" +
                  "code = h.wait()\n" +
                  "assert(code != 0, \"timed-out child must not exit cleanly\")\n"
    fs.writeFile(child, childSource)
    hbFile = real + "/hb.txt"
    fs.writeFile(hbFile, "")
    rc = os.system("\"" + bin + "\" \"" + child + "\" \"" + hbFile + "\"")
    assert(rc == 0, "timeout child failed: " + str(rc))
    assert(fs.readFile(hbFile).len > 0, "the descendant never wrote its heartbeat")
    # The descendant writes twice a second; an unchanged size across three
    # seconds means it is gone.
    settled = false
    for i : range(10) {
        sizeA = fs.readFile(hbFile).len
        time.sleep(3)
        sizeB = fs.readFile(hbFile).len
        if sizeA == sizeB {
            settled = true
            break
        }
    }
    assert(settled, "a descendant process survived the managed-tree timeout: heartbeat still growing")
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
