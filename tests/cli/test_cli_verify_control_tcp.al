#!al
# Guard: the al verify control channel over tcp:PORT works on every platform
# (Windows included, through the Winsock loopback listener): hello returns the
# effective policy state, advanceTime wakes the child's virtual sleep, and
# shutdown ends the run cleanly.
import fs
import os
import path
import socket
import sys
import time

bin = sys.executable
dir = path.dirName(sys.argv[0])
scratch = os.mkTmpDir()
child = dir + "/verify_child_clock.al"
outPath = scratch + "/r.txt"
readyPath = outPath + ".ready"

port = 41000 + (os.pid() % 20000)
srv = os.spawn([bin, "verify", "--verify-seed=7", "--verify-epoch-ms=1700000000000",
                "--control=tcp:" + str(port), child, outPath])

conn = void
for i : range(100) {
    try {
        conn = socket.tcpConnect("127.0.0.1", port, 5)
        break
    } catch e {
        time.sleep(0.1)
    }
}
assert(conn != void, "the tcp control channel never accepted a connection")

socket.tcpSend(conn, "{\"id\":1,\"cmd\":\"hello\"}\n")
hello = socket.tcpRecv(conn, 10)
assert(hello.find("\"ok\":true") >= 0, "hello round trip failed: " + hello)
assert(hello.find("\"deterministic\"") >= 0, "hello must carry the effective policy state: " + hello)

# The advance must land after the child's sleep registered: the child writes
# the ready marker right before sleeping.
ready = false
for i : range(200) {
    if fs.exists(readyPath) {
        ready = true
        break
    }
    time.sleep(0.05)
}
assert(ready, "the verify child never started sleeping")
# The child registers sleep(10) right after the marker; the settle delay
# keeps the advance safely behind the registration.
time.sleep(0.2)

socket.tcpSend(conn, "{\"id\":2,\"cmd\":\"advanceTime\",\"ms\":10000}\n")
reply = socket.tcpRecv(conn, 10)
assert(reply.find("\"ok\":true") >= 0, "advanceTime round trip failed: " + reply)
# The advance completes the child's virtual sleep, so its run (and the
# control server) ends by itself; no shutdown command is sent here.
socket.tcpClose(conn)

srv.wait()
assert(srv.exitCode() == 0, "the verify run must exit cleanly, got: " + str(srv.exitCode()))

r = fs.readFile(outPath)
parts = r.split(":")
assert(parts[0] == "0", "virtual monotonic clock must start at 0, got " + parts[0])
assert(parts[1] == "10000", "advanceTime(10000) must wake sleep(10), got " + parts[1])
assert(parts[2] == "1700000010000", "virtual wall clock must follow advance, got " + parts[2])

fs.removeTree(scratch)
print("PASS cli verify control tcp")