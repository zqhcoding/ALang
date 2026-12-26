#!al
# Child fixture: under a net "none" sandbox policy a unix-domain connect to
# a live control server must succeed (the sandbox keeps the Unix family
# usable for IPC).
import socket
import sys

sock = sys.argv[1]
try {
    conn = socket.unixConnect(sock, timeout=10)
    socket.tcpSend(conn, "{\"id\":1,\"cmd\":\"hello\"}\n")
    reply = socket.tcpRecv(conn, 10)
    socket.tcpClose(conn)
    if reply.find("\"ok\":true") < 0 {
        print("UNIX-SANDBOX-BAD-REPLY: " + reply)
        sys.exit(1)
    }
    print("UNIX-SANDBOX-OK")
} catch e {
    print("UNIX-SANDBOX-FAIL: " + type(e).name + " errno=" + str(e.errno))
    sys.exit(1)
}
