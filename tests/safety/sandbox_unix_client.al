#!al
# Child fixture: under a net "none" sandbox policy a unix-domain connect to
# a live control server must succeed (the sandbox keeps the Unix family
# usable for IPC). The connect retries while the server starts (fs.exists
# cannot see the Windows AF_UNIX endpoint file, so readiness is probed by
# connecting), the hello round trip asserts the channel, and the fixture
# advances the virtual clock past the server's sleeper so the run ends and
# releases its endpoint.
import socket
import sys
import time

sock = sys.argv[1]
try {
    conn = void
    for i : range(100) {
        try {
            conn = socket.unixConnect(sock, timeout=2)
            break
        } catch e {
            time.sleep(0.1)
        }
    }
    if conn == void {
        print("UNIX-SANDBOX-NO-SERVER")
        sys.exit(1)
    }
    socket.tcpSend(conn, "{\"id\":1,\"cmd\":\"hello\"}\n")
    reply = socket.tcpRecv(conn, 10)
    if reply.find("\"ok\":true") < 0 {
        print("UNIX-SANDBOX-BAD-REPLY: " + reply)
        sys.exit(1)
    }
    socket.tcpSend(conn, "{\"id\":2,\"cmd\":\"advanceTime\",\"ms\":700000}\n")
    advanced = socket.tcpRecv(conn, 10)
    if advanced.find("\"ok\":true") < 0 {
        print("UNIX-SANDBOX-BAD-ADVANCE: " + advanced)
        sys.exit(1)
    }
    socket.tcpClose(conn)
    print("UNIX-SANDBOX-OK")
} catch e {
    print("UNIX-SANDBOX-FAIL: " + type(e).name + " errno=" + str(e.errno))
    sys.exit(1)
}
