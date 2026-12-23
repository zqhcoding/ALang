#!al
# Child fixture: under a sandbox policy without network access an outbound
# loopback connection must fail; with network allowed the same connection
# succeeds. The parent holds the listening socket.
import socket
import sys

port = int(sys.argv[1])
expectBlocked = sys.argv[2] == "blocked"
connected = false
try {
    h = socket.tcpConnect("127.0.0.1", port)
    connected = true
    socket.tcpClose(h)
} catch e {
    connected = false
}
if expectBlocked {
    assert(!connected, "the sandbox must block outbound connections")
    print("NET-BLOCKED-OK")
} else {
    assert(connected, "the sandbox must allow outbound connections when network is allowed")
    print("NET-ALLOWED-OK")
}
