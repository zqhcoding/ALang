#!al
# SPEC 16.3 socket: manual listener + tcpAccept (server accept without the
# built-in echo service), per SPEC_zh 12.3.2 tcpListen/tcpAccept sections.
import socket
import time

srv = socket.tcpListen("127.0.0.1", 19970, manual=true)

function Client() {
    c = socket.tcpConnect("127.0.0.1", 19970)
    socket.tcpSend(c, "spec")
    socket.tcpRecv(c, 3)
    socket.tcpClose(c)
    return "done"
}

cl = co Client()
time.sleep(0.2)
conn = socket.tcpAccept(srv, 3)
got = socket.tcpRecv(conn, 3)
assert(got == "spec", "accepted connection should receive client data")
socket.tcpSend(conn, "ack")
socket.tcpClose(conn)
assert(cl.result == "done", "client should complete")

# tcpAccept on an echo-mode listener is a TypeError.
srvEcho = socket.tcpListen("127.0.0.1", 19971)
try {
    socket.tcpAccept(srvEcho, 1)
    assert(false, "tcpAccept on echo listener should throw")
} catch e : TypeError {
    # expected
}
socket.udpClose(srvEcho)
socket.udpClose(srv)
