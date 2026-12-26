#!al
# Mirror of the socket.unixConnect contract: a Unix-domain stream client with
# the tcpConnect connection-object shape. Typed missing-path failure and a
# hello round trip against an al verify unix control server.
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

if sys.platform == "windows" {
    # AF_UNIX needs Windows 10 1803+; the socket suite covers the platform
    # probe, this mirror skips without the family.
    shape = ""
    try {
        socket.unixConnect(sockPath + ".missing", timeout=2)
    } catch e : FileNotFoundError {
        shape = "enoent"
    } catch e {
        shape = type(e).name
    }
    if shape != "enoent" {
        print("SKIP mirror unix connect: no AF_UNIX support on this Windows host")
        sys.exit(0)
    }
}

thrown = false
try {
    socket.unixConnect(sockPath + ".missing", timeout=2)
} catch e : FileNotFoundError {
    thrown = true
}
assert(thrown, "missing socket path must raise FileNotFoundError")

childPath = scratch + "/ctl_child.al"
fs.writeFile(childPath, "import time\ntime.sleep(600)\n")

srv = os.spawn([bin, "verify", "--verify-seed=7", "--control=unix:" + sockPath, childPath])
ready = false
for i : range(100) {
    if fs.exists(sockPath) {
        ready = true
        break
    }
    time.sleep(0.05)
}
assert(ready, "the verify control server did not create its unix socket")

conn = socket.unixConnect(sockPath, timeout=10)
socket.tcpSend(conn, "{\"id\":1,\"cmd\":\"hello\"}\n")
reply = socket.tcpRecv(conn, 10)
socket.tcpClose(conn)
assert(reply.find("\"ok\":true") >= 0, "hello round trip failed: " + reply)

fs.removeTree(scratch)
print("PASS mirror unix connect")
