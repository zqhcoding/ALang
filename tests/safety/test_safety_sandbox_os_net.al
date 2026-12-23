#!al
# Guard (macOS Seatbelt / Linux Landlock): the sandbox policy's network mode is
# enforced. With net "none" an outbound connection to a loopback listener
# fails, and with net "all" the same connection succeeds. The listener stays
# in this process; the kernel completes the child's handshake through the
# listen backlog.
import os
import sys
import path
import fs
import socket

function SysExec() {
    return sys.executable
}

if sys.platform != "darwin" && sys.platform != "linux" && sys.platform != "windows" {
    print("SKIP safety sandbox network on this platform")
} else {
    bin = SysExec()
    dir = path.dirName(sys.argv[0])
    child = dir + "/sandbox_net_child.al"
    scratch = os.mkTmpDir()
    real = fs.realpath(scratch).replace("\\", "/")
    rootReal = fs.realpath(path.dirName(path.dirName(path.dirName(bin)))).replace("\\", "/")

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
        if sys.platform == "darwin" {
            fs.writeFile(policyPath, "{\"version\":1,\"fs\":{\"read\":[\"/\"],\"write\":[\"" + real +
                                     "\"]},\"net\":\"" + netMode + "\",\"exec\":[\"/bin/sh\"]}")
        } else if sys.platform == "windows" {
            fs.writeFile(policyPath, "{\"version\":1,\"fs\":{\"read\":[\"" + real +
                                     "\"],\"write\":[\"" + real + "\"]},\"net\":\"" + netMode + "\"}")
        } else {
            fs.writeFile(policyPath, "{\"version\":1,\"fs\":{\"read\":[\"" + rootReal +
                                     "\",\"/usr\",\"/etc\",\"/proc\",\"/dev\",\"/sys\"],\"write\":[\"" + real +
                                     "\"]},\"net\":\"" + netMode + "\"}")
        }
        return policyPath
    }

    # A host whose kernel does not enable the Landlock LSM fail-closes every
    # policy (the filesystem rules cannot be enforced), so the network
    # assertions cannot run there.
    landlockEnabled = true
    if sys.platform == "linux" {
        probe = os.popen("\"" + bin + "\" --sandbox-os=\"" + PolicyPath("probe.json", "none") +
                         "\" --code \"print(1)\" 2>&1")
        landlockEnabled = probe.find("Landlock is unavailable") < 0
    }

    if !landlockEnabled {
        socket.tcpClose(listener)
        fs.removeTree(scratch)
        print("SKIP safety sandbox network: this kernel does not enable the Landlock LSM")
    } else if sys.platform == "windows" {
        # The AppContainer blocks loopback with and without the outbound
        # network capabilities (the documented platform limitation): net=none
        # and net=all must both fail the loopback connect, while the sandboxed
        # child itself runs fine under both policies.
        blocked = os.popen("\"" + bin + "\" --sandbox-os=\"" + PolicyPath("none.json", "none") + "\" \"" + child +
                           "\" " + str(port) + " blocked 2>&1")
        assert(blocked.find("NET-BLOCKED-OK") >= 0, "net none must block loopback in the container: " + blocked)
        allowed = os.popen("\"" + bin + "\" --sandbox-os=\"" + PolicyPath("all.json", "all") + "\" \"" + child +
                           "\" " + str(port) + " blocked 2>&1")
        assert(allowed.find("NET-BLOCKED-OK") >= 0, "net all must still block loopback in the container: " + allowed)
        socket.tcpClose(listener)
        fs.removeTree(scratch)
        print("PASS safety sandbox network")
    } else {
        blocked = os.popen("\"" + bin + "\" --sandbox-os=\"" + PolicyPath("none.json", "none") + "\" \"" + child +
                           "\" " + str(port) + " blocked 2>&1")
        assert(blocked.find("NET-BLOCKED-OK") >= 0, "net none must block outbound connections: " + blocked)

        allowed = os.popen("\"" + bin + "\" --sandbox-os=\"" + PolicyPath("all.json", "all") + "\" \"" + child +
                           "\" " + str(port) + " allowed 2>&1")
        assert(allowed.find("NET-ALLOWED-OK") >= 0, "net all must allow outbound connections: " + allowed)
        socket.tcpClose(listener)
        fs.removeTree(scratch)
        print("PASS safety sandbox network")
    }
}
