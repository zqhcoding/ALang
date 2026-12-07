import socket
import time

# The recv family requires a connection object: a listener handle, a UDP
# handle, or a plain object is a TypeError (the syscall-level failure of a
# recv on a listening fd - ENOTCONN - must not surface instead of the
# contract error). A closed connection stays the idempotent no-op shape:
# tcpRecv returns void, tcpRecvBytes returns void, per SPEC.

const PORT = 19155

function ExpectTypeError(thunk, label) {
    threw = false
    exName = ""
    try {
        thunk()
    } catch e {
        threw = true
        exName = type(e).name
    }
    assert(threw, label + ": expected an exception, got none")
    assert(exName == "TypeError", label + ": expected TypeError, got " + exName)
}

listener = socket.tcpListen("127.0.0.1", PORT, manual=true)
udp = socket.udpBind("127.0.0.1", 19156)

# non-connection handles into the recv family
ExpectTypeError(function() { return socket.tcpRecv(listener, 0.2) }, "tcpRecv on listener")
ExpectTypeError(function() { return socket.tcpRecvBytes(listener, 64, 0.2) }, "tcpRecvBytes on listener")
ExpectTypeError(function() { return socket.tcpRecv(udp, 0.2) }, "tcpRecv on udp handle")
ExpectTypeError(function() { return socket.tcpRecv({"nope": 1}, 0.2) }, "tcpRecv on plain dict")
ExpectTypeError(function() { return socket.tcpRecvBytes({"nope": 1}, 64, 0.2) }, "tcpRecvBytes on plain dict")

# datagram family requires the udpBind handle
ExpectTypeError(function() { return socket.udpSendTo(listener, "x", "127.0.0.1", 19156) }, "udpSendTo on listener")
ExpectTypeError(function() { return socket.udpRecvFrom(listener, 0.2) }, "udpRecvFrom on listener")

conn = socket.tcpConnect("127.0.0.1", PORT, 3)
assert(conn != void, "control connection must establish")
ExpectTypeError(function() { return socket.udpSendTo(conn, "x", "127.0.0.1", 19156) }, "udpSendTo on tcp conn")
ExpectTypeError(function() { return socket.udpRecvFrom(conn, 0.2) }, "udpRecvFrom on tcp conn")

# int-arg type errors keep their existing shape
ExpectTypeError(function() { return socket.tcpRecv(42) }, "tcpRecv on int")

# closed connection: idempotent void, not TypeError
socket.tcpClose(conn)
r1 = socket.tcpRecv(conn)
assert(r1 == void, %"tcpRecv on a closed connection must be void, got: {type(r1).name}")
r2 = socket.tcpRecvBytes(conn)
assert(r2 == void, %"tcpRecvBytes on a closed connection must be void, got: {type(r2).name}")

socket.udpClose(udp)
socket.udpClose(listener)
print("test_socket_recv_family_types passed")
