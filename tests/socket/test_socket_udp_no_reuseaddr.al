import socket

# A datagram endpoint follows the POSIX bind contract: a second bind to the
# same address and port fails with EADDRINUSE. The old unconditional
# SO_REUSEADDR let a wildcard binding and a specific-address binding share
# one port silently, splitting the datagram stream between two handles.
# TCP listeners keep SO_REUSEADDR (SPEC: fast rebind after close) - only the
# UDP path drops it.

function ExpectBindOSError(host, port, label) {
    threw = false
    exName = ""
    try {
        socket.udpBind(host, port)
    } catch e {
        threw = true
        exName = type(e).name
    }
    assert(threw, label + ": expected an exception, got none")
    assert(exName == "OSError", label + ": expected OSError, got " + exName)
}

# same host:port twice
u1 = socket.udpBind("127.0.0.1", 19158)
assert(u1 != void, "first bind must succeed")
ExpectBindOSError("127.0.0.1", 19158, "second bind to the same address")
socket.udpClose(u1)

# after an explicit close the port is free again (no TCP-style TIME_WAIT on
# datagram sockets, so the rebind needs no SO_REUSEADDR)
u2 = socket.udpBind("127.0.0.1", 19158)
assert(u2 != void, "rebind after close must succeed")
socket.udpClose(u2)

print("test_socket_udp_no_reuseaddr passed")
