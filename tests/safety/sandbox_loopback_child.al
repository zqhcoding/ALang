#!al
# Child fixture for the sandbox loopback network mode. "serve <port>" binds
# the loopback address and answers one request; "connect <host> <port>" dials
# an address and reports whether the sandbox allowed the attempt.
import os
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
} else if mode == "self" {
    # Both ends inside one sandbox: a listener on the loopback address
    # answers a client in the same run, which proves the loopback interface
    # of the sandbox's network namespace works.
    port = int(sys.argv[2])
    try {
        listener = socket.tcpListen("127.0.0.1", port, manual=true)
        conn = socket.tcpConnect("127.0.0.1", port, 10)
        accepted = socket.tcpAccept(listener, 10)
        socket.tcpSend(conn, "LOOP-SELF-PING")
        reply = socket.tcpRecv(accepted, 10)
        socket.tcpClose(conn)
        socket.tcpClose(accepted)
        if reply.find("LOOP-SELF-PING") >= 0 {
            print("LOOP-SELF-OK")
        } else {
            print("LOOP-SELF-BAD " + reply)
        }
    } catch e {
        print("LOOP-SELF-FAIL " + type(e).name)
    }
} else if mode == "connect6" {
    # The socket module is IPv4, so the IPv6 loopback probe runs netcat as
    # a managed child and reports whether its connect succeeded.
    port = int(sys.argv[2])
    probe = os.popen("nc -z -w 2 ::1 " + str(port) + " 2>&1 && echo NC-V6-OK")
    if probe.find("NC-V6-OK") >= 0 {
        print("CONNECT6-ALLOWED")
    } else {
        print("CONNECT6-DENIED")
    }
}
