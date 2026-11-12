#!al
# SPEC 16.3 socket: byte-faithful TCP I/O (tcpRecvBytes + tcpSend bytes),
# per SPEC_zh 12.3.2 tcpRecvBytes/tcpSend sections.
import socket
import time

srv = socket.tcpListen("127.0.0.1", 19975, manual=true)

function Client() {
    c = socket.tcpConnect("127.0.0.1", 19975)
    socket.tcpSend(c, b"\x00\xff\x00data")
    socket.tcpRecvBytes(c, 4096, 3)
    socket.tcpClose(c)
    return "done"
}

cl = co Client()
time.sleep(0.2)
conn = socket.tcpAccept(srv, 3)
got = socket.tcpRecvBytes(conn, 4096, 3)
assert(got.len == 7, "byte length mismatch")
assert(got.hex() == "00ff0064617461", "byte fidelity mismatch")

# maxBytes bounds: out-of-range throws TypeError (per-call cap [1, 1MB])
try {
    socket.tcpRecvBytes(conn, 0, 1)
    assert(false, "maxBytes=0 should throw")
} catch e : TypeError {
    # expected
}
try {
    socket.tcpRecvBytes(conn, 99999999, 1)
    assert(false, "maxBytes above the cap should throw")
} catch e : TypeError {
    # expected
}

socket.tcpSend(conn, b"\xfe\x00")
r = cl.result
assert(r == "done", "client should complete")
socket.tcpClose(conn)
socket.udpClose(srv)
