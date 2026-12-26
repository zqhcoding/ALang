#!al
# Guard: socket.unixConnect - Unix-domain stream client with the tcpConnect
# connection-object shape. Covers the hello/advanceTime round trip against an
# al verify unix control server (in a coroutine, so the dual-mode park path is
# exercised), the typed failures (missing path, refused connection, argument
# contract), and the path-length ceiling. The verify child sleeps in virtual
# time; the final advance drives it to completion, which is what makes the
# server node outlive the listener for the refused-connection case.
import fs
import os
import path
import socket
import sys
import time

bin = sys.executable
dir = path.dirName(sys.argv[0])
scratch = os.mkTmpDir()
real = fs.realpath(scratch)
sockPath = real + "/ctl.sock"

childPath = scratch + "/ctl_child.al"
fs.writeFile(childPath, "import time\ntime.sleep(600)\n")

if sys.platform == "windows" {
    # AF_UNIX is a Windows 10 1803+ feature. Probe it through the typed
    # missing-path error; a host without the family skips the fixture.
    shape = ""
    try {
        socket.unixConnect(sockPath + ".missing", timeout=2)
    } catch e : FileNotFoundError {
        shape = "enoent"
    } catch e {
        shape = type(e).name
    }
    if shape != "enoent" {
        print("SKIP socket unix connect: no AF_UNIX support on this Windows host (" + shape + ")")
        sys.exit(0)
    }
}

# 1) Missing socket path raises the typed file error.
thrown = ""
try {
    socket.unixConnect(sockPath + ".missing", timeout=2)
} catch e : FileNotFoundError {
    thrown = "FileNotFoundError"
    assert(e.path == sockPath + ".missing", "missing-path error must carry .path, got: " + str(e.path))
}
assert(thrown == "FileNotFoundError", "missing socket path must raise FileNotFoundError, got: " + thrown)

# 2) Argument contract.
for bad : ["", 123, void] {
    threwType = false
    try {
        socket.unixConnect(bad)
    } catch e : TypeError {
        threwType = true
    }
    assert(threwType, "unixConnect(" + str(bad) + ") must raise TypeError")
}
threwType = false
try {
    socket.unixConnect(sockPath, timeout="x")
} catch e : TypeError {
    threwType = true
}
assert(threwType, "unixConnect timeout must reject non-numbers")

# 3) Path beyond the sockaddr_un sun_path ceiling raises OSError.
longPath = real + "/" + "x".repeat(200)
threwLen = false
try {
    socket.unixConnect(longPath, timeout=2)
} catch e : OSError {
    threwLen = true
    assert(e.errno != 0, "path-too-long error must carry .errno")
}
assert(threwLen, "an overlong unix path must raise OSError")

# 4) Round trip against an al verify unix control server, driven inside a
#    coroutine so the dual-mode park path is covered. One connection drives
#    the whole run: hello, a partial advance, then the final advance that
#    completes the child's virtual sleep and ends its run.
function DriveControl(serverSock) {
    conn = socket.unixConnect(serverSock, timeout=10)
    socket.tcpSend(conn, "{\"id\":1,\"cmd\":\"hello\"}\n")
    reply = socket.tcpRecv(conn, 10)
    if reply.find("\"ok\":true") < 0 {
        return "BAD-HELLO: " + reply
    }
    socket.tcpSend(conn, "{\"id\":2,\"cmd\":\"advanceTime\",\"ms\":5000}\n")
    reply2 = socket.tcpRecv(conn, 10)
    if reply2.find("\"ok\":true") < 0 {
        return "BAD-ADVANCE: " + reply2
    }
    socket.tcpSend(conn, "{\"id\":3,\"cmd\":\"advanceTime\",\"ms\":600000}\n")
    reply3 = socket.tcpRecv(conn, 10)
    if reply3.find("\"ok\":true") < 0 {
        return "BAD-FINAL: " + reply3
    }
    socket.tcpClose(conn)
    return "ROUNDTRIP-OK"
}

srv = os.spawn([bin, "verify", "--verify-seed=3", "--control=unix:" + sockPath, childPath])
ready = false
for i : range(100) {
    if fs.exists(sockPath) {
        ready = true
        break
    }
    time.sleep(0.05)
}
assert(ready, "the verify control server did not create its unix socket")

job = co DriveControl(sockPath)
result = job.result
assert(result == "ROUNDTRIP-OK", "unix control round trip failed: " + result)

# 5) Refused connection: the child's run ended with the final advance, the
#    listener is gone, and the socket node outlives it.
srv.wait()
assert(srv.exitCode() == 0, "the verify server child must exit cleanly, got: " + str(srv.exitCode()))
threwRefused = ""
try {
    socket.unixConnect(sockPath, timeout=5)
} catch e : ConnectionRefusedError {
    threwRefused = "refused"
    assert(e.path == sockPath, "refused error must carry .path, got: " + str(e.path))
}
assert(threwRefused == "refused", "connecting to a dead unix server must raise ConnectionRefusedError, got: " + threwRefused)

fs.removeTree(scratch)
print("PASS socket unix connect")
