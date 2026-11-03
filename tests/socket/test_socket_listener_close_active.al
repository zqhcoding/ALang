#!al
# Guard: closing a listener with active accepted connections must not crash
# (issue: use-after-free in OnClientReadEvent via the listener context).
#
# The client watchers used to carry the LISTENER's SocketContext as
# user-data; closing the listener (udpClose on the handle) freed that ctx
# while the accepted fd's watcher stayed armed, so the next dispatch
# dereferenced freed memory (~1/5 SIGSEGV per round on the repro loop).
# The watcher now carries the VM-owned api handle. This guard drives the
# race shape repeatedly: listen -> client echo round -> close listener
# immediately, 30 rounds, asserting the process survives every round.
import socket

BASE = 20931

for round : range(30) {
    port = BASE + round
    srv = socket.tcpListen("127.0.0.1", port)

    function EchoRound(p) {
        conn = socket.tcpConnect("127.0.0.1", p, 3000)
        if conn == void {
            return "connect failed"
        }
        sent = socket.tcpSend(conn, "ping" + str(p))
        if sent < 4 {
            socket.tcpClose(conn)
            return "send failed"
        }
        data = socket.tcpRecv(conn)
        socket.tcpClose(conn)
        if data == "ping" + str(p) {
            return "ok"
        }
        return "echo mismatch: " + data
    }

    c = co EchoRound(port)
    result = c.result
    assert(result == "ok", "round " + str(round) + " echo failed: " + result)

    # Close the listener while the connection may still be tearing down --
    # the race window the crash lived in.
    socket.udpClose(srv)
}

<: "test_socket_listener_close_active: PASS"
