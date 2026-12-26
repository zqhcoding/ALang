#!al
# Child fixture for the sandbox loopback network mode. "serve <port>" binds
# the loopback address and answers one request; "connect <host> <port>" dials
# an address and reports whether the sandbox allowed the attempt.
import socket
import sys

mode = sys.argv[1]
if mode == "serve" {
    port = int(sys.argv[2])
    try {
        listener = socket.tcpListen("127.0.0.1", port, manual=true)
        # Two answers: the host-side probe and the sandboxed loopback client
        # each take one, so the listener must stay armed for both.
        for i : range(2) {
            conn = socket.tcpAccept(listener, 25)
            socket.tcpRecv(conn, 5)
            socket.tcpSend(conn, "LOOP-SERVE-OK")
            socket.tcpClose(conn)
        }
        print("SERVE-DONE")
    } catch e {
        print("SERVE-FAIL " + type(e).name)
        sys.exit(1)
    }
} else if mode == "connect" {
    host = sys.argv[2]
    port = int(sys.argv[3])
    try {
        conn = socket.tcpConnect(host, port, 10)
        socket.tcpClose(conn)
        print("CONNECT-ALLOWED")
    } catch e {
        print("CONNECT-DENIED " + type(e).name)
    }
}
