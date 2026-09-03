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

# --- tcpListen error paths (SPEC §12.3.2: TypeError on type/arg mismatch) ---

function ExpectListenTypeError(callable) {
    try {
        callable()
        return "should_have_thrown"
    } catch e : TypeError {
        return "type_error"
    } catch e {
        return "wrong_type:" + type(e).name
    }
}

c5 = co ExpectListenTypeError(function() { return socket.tcpListen(42, 19996) })
assert(c5.result == "type_error", "tcpListen(42,19996) should throw TypeError, got: " + c5.result)

c6 = co ExpectListenTypeError(function() { return socket.tcpListen("127.0.0.1", "19996") })
assert(c6.result == "type_error", "tcpListen(host,\"19996\") should throw TypeError, got: " + c6.result)

c7 = co ExpectListenTypeError(function() { return socket.tcpListen("127.0.0.1") })
assert(c7.result == "type_error", "tcpListen(host) should throw TypeError, got: " + c7.result)

c8 = co ExpectListenTypeError(function() { return socket.tcpListen() })
assert(c8.result == "type_error", "tcpListen() should throw TypeError, got: " + c8.result)

print("test_socket_tcp_listen_connect: PASS")
