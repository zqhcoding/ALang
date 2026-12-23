#!al
# Guard (macOS Seatbelt): the sandbox policy's network mode is enforced. With
# net "none" an outbound connection to a loopback listener fails, and with
# net "all" the same connection succeeds. The listener stays in this process;
# the kernel completes the child's handshake through the listen backlog.
import os
import sys
import path
import fs
import socket

function SysExec() {
    return sys.executable
}

if sys.platform != "darwin" {
    print("SKIP safety sandbox network on this platform")
} else {
    bin = SysExec()
    dir = path.dirName(sys.argv[0])
    child = dir + "/sandbox_net_child.al"
    scratch = os.mkTmpDir()
    real = fs.realpath(scratch)

    port = 40000 + (os.pid() % 20000)
    listener = void
    attempts = 0
    while listener == void && attempts < 20 {
        try {
            listener = socket.tcpListen("127.0.0.1", port)
        } catch e {
            port = port + 1
        }
        attempts = attempts + 1
    }
    assert(listener != void, "no loopback port was available for the sandbox network probe")

    function PolicyPath(name, netMode) {
        policyPath = scratch + "/" + name
        fs.writeFile(policyPath, "{\"version\":1,\"fs\":{\"read\":[\"/\"],\"write\":[\"" + real +
                                 "\"]},\"net\":\"" + netMode + "\",\"exec\":[\"/bin/sh\"]}")
        return policyPath
    }

    blocked = os.popen("\"" + bin + "\" --sandbox-os=\"" + PolicyPath("none.json", "none") + "\" \"" + child + "\" " +
                       str(port) + " blocked 2>&1")
    assert(blocked.find("NET-BLOCKED-OK") >= 0, "net none must block outbound connections: " + blocked)

    allowed = os.popen("\"" + bin + "\" --sandbox-os=\"" + PolicyPath("all.json", "all") + "\" \"" + child + "\" " +
                       str(port) + " allowed 2>&1")
    assert(allowed.find("NET-ALLOWED-OK") >= 0, "net all must allow outbound connections: " + allowed)
    socket.tcpClose(listener)
    fs.removeTree(scratch)
    print("PASS safety sandbox network")
}
