# Test socket TCP close - SPEC 12.3.2
import socket

PORT = 19998

listener = socket.tcpListen("127.0.0.1", PORT)

# --- close on a valid connection ---

function ConnectAndClose() {
    conn = socket.tcpConnect("127.0.0.1", PORT)
    if conn == void {
        return "connect failed"
    }
    socket.tcpClose(conn)
    # Idempotent: closing an already-closed connection is a no-op (SPEC).
    socket.tcpClose(conn)
    # Sending on the closed connection throws BrokenPipeError (SPEC §12.3.2).
    try {
        socket.tcpSend(conn, "data")
        return "send_should_have_thrown"
    } catch e : BrokenPipeError {
        return "closed+brokepipe"
    } catch e {
        return "send_wrong_type:" + type(e).name
    }
}

c = co ConnectAndClose()
result = c.result
assert(result == "closed+brokepipe", "connect+close+send expected BrokenPipeError, got: " + result)

# --- tcpClose type errors (SPEC §12.3.0: TypeError) ---

function ExpectTcpCloseTypeError(callable) {
    try {
        callable()
        return "should_have_thrown"
    } catch e : TypeError {
        return "type_error"
    } catch e {
        return "wrong_type:" + type(e).name
    }
}

c2 = co ExpectTcpCloseTypeError(function() { return socket.tcpClose(42) })
assert(c2.result == "type_error", "tcpClose(42) should throw TypeError, got: " + c2.result)

c3 = co ExpectTcpCloseTypeError(function() { return socket.tcpClose() })
assert(c3.result == "type_error", "tcpClose() should throw TypeError, got: " + c3.result)

c4 = co ExpectTcpCloseTypeError(function() { return socket.tcpClose({"key": "value"}) })
assert(c4.result == "type_error", "tcpClose(dict) should throw TypeError, got: " + c4.result)

# --- listener handle: udpClose(listener) closes cleanly (SPEC §12.3.2) ---

socket.udpClose(listener)

print("test_socket_tcp_close: PASS")
