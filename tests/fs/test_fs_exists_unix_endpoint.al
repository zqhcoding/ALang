#!al
# Guard: fs.exists sees a live AF_UNIX endpoint file on every platform. On
# Windows the endpoint is a reparse-point file the CRT stat cannot open, so
# the existence query used to answer false while the endpoint was connectable
# (record 580). The endpoint here is hosted by `al verify --control=unix:`,
# the same shape the record measured; the host side asserts the existence
# contract and then ends the run by advancing the verifier's virtual clock.
import fs
import os
import path
import socket
import sys
import time

bin = sys.executable
scratch = os.mkTmpDir()
real = fs.realpath(scratch).replace("\\", "/")
sockPath = real + "/exists_endpoint.sock"
sleeper = scratch + "/sleeper.al"
fs.writeFile(sleeper, "import time\ntime.sleep(600)\n")

srv = os.spawn([bin, "verify", "--control=unix:" + sockPath, sleeper])

conn = void
for i : range(100) {
    try {
        conn = socket.unixConnect(sockPath, timeout=2)
        break
    } catch e {
        time.sleep(0.1)
    }
}
assert(conn != void, "the control endpoint never accepted a connection")

# The endpoint file exists as a directory entry on every platform; isFile and
# isDir are false on both (a socket is neither; on Windows the CRT stat
# cannot classify the reparse point at all).
assert(fs.exists(sockPath), "fs.exists must see the live AF_UNIX endpoint: " + sockPath)
assert(!fs.isFile(sockPath), "the AF_UNIX endpoint is not a regular file")
assert(!fs.isDir(sockPath), "the AF_UNIX endpoint is not a directory")

# End the run by advancing the virtual clock past the sleeper's virtual
# sleep: a parked verify run ends only when its script finishes, which
# releases the endpoint file before the scratch cleanup.
socket.tcpSend(conn, "{\"id\":1,\"cmd\":\"hello\"}\n")
reply = socket.tcpRecv(conn, 10)
assert(reply.find("\"ok\":true") >= 0, "the control channel must answer hello: " + reply)
socket.tcpSend(conn, "{\"id\":2,\"cmd\":\"advanceTime\",\"ms\":700000}\n")
advanceReply = socket.tcpRecv(conn, 10)
assert(advanceReply.find("\"ok\":true") >= 0, "advanceTime must be acknowledged: " + advanceReply)
socket.tcpClose(conn)
srv.wait()

fs.removeTree(scratch)
print("PASS fs exists unix endpoint")
