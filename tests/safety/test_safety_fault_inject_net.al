#!al
# Guard: fault injection covers the network operations. A rule for
# socket.connect and one for http.request fail exactly the matching call with
# the configured errno and leave the next call untouched.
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
    print("SKIP safety fault inject net on Windows")
} else {
    bin = SysExec()
    dir = EntryDir()
    child = dir + "/fault_net_child.al"
    rules = "socket.connect:127.0.0.1:111:1;http.request:http://127.0.0.1:1/:111:1"
    out = os.popen("\"" + bin + "\" --event-fd=1 --fault-inject=\"" + rules + "\" \"" + child + "\" 2>&1")
    assert(out.find("NET-FAULT-OK") >= 0, "network fault injection child failed: " + out)
    count = 0
    for line : out.split("\n") {
        if line.find("\"type\":\"fault_injected\"") >= 0 {
            count = count + 1
        }
    }
    assert(count == 2, "both injected faults must be recorded, got: " + str(count))
    print("PASS safety fault inject net")
}
