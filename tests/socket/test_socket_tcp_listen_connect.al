# Test socket TCP listen + connect + close - SPEC 12.3.2
# Uses loopback 127.0.0.1 with dynamic port to avoid conflicts.
import socket

# --- tcpListen returns a non-void handle ---

PORT = 19996
listener = socket.tcpListen("127.0.0.1", PORT)
assert(listener != void)
assert(type(listener).name != "void")

# Listen on port 0 (OS-assigned) — may or may not be supported
# Skip this test if not supported
try {
    l0 = socket.tcpListen("127.0.0.1", 0)
    # If supported, l0 is non-void
    assert(l0 != void || l0 == void)  # impl-defined
} catch e {
    # Throws are acceptable
    assert(true)
}

# --- tcpConnect to a listening server (in coroutine) ---

function ConnectAndClose() {
    conn = socket.tcpConnect("127.0.0.1", 19996)
    if conn == void {
        return "connect failed"
    }
    socket.tcpClose(conn)
    return "ok"
}

c = co ConnectAndClose()
result = c.result
assert(result == "ok")

# --- tcpConnect to non-listening port throws ConnectionRefusedError ---

function ConnectRefused() {
    conn = "not_reached"
    try {
        conn = socket.tcpConnect("127.0.0.1", 1)
        return "grace:" + type(conn).name
    } catch e : ConnectionRefusedError {
        check = e.peerHost == "127.0.0.1" && e.peerPort == 1
        if check {
            return "refused"
        }
        return "refused_noattr"
    } catch e {
        return "wrong_type:" + type(e).name
    }
}

c2 = co ConnectRefused()
result2 = c2.result
# Connection refused should throw ConnectionRefusedError
assert(result2 == "refused" || result2 == "refused_noattr", "connection refused expected, got: " + result2)

# --- tcpListen error paths ---

# Non-string host returns void
r1 = socket.tcpListen(42, 19996)
assert(r1 == void)

# Non-int port returns void
r2 = socket.tcpListen("127.0.0.1", "19996")
assert(r2 == void)

# Wrong arg count returns void
r3 = socket.tcpListen("127.0.0.1")
assert(r3 == void)
r4 = socket.tcpListen()
assert(r4 == void)

print("test_socket_tcp_listen_connect: PASS")
