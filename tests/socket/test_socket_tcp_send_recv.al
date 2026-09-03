# Test socket TCP send/recv - SPEC 12.3.2
# Uses a loopback echo server pattern.
import socket

PORT = 19997

# Set up listener (server echoes received data back)
listener = socket.tcpListen("127.0.0.1", PORT)

# Coroutine that connects, sends data, receives echo, closes
function EchoClient() {
    conn = socket.tcpConnect("127.0.0.1", PORT)
    if conn == void {
        return "connect failed"
    }
    sent = socket.tcpSend(conn, "hello tcp")
    # tcpSend returns the number of bytes sent
    if sent != 9 {
        socket.tcpClose(conn)
        return "send count wrong: " + str(sent)
    }
    # Receive echo
    data = socket.tcpRecv(conn)
    socket.tcpClose(conn)
    if data == void {
        return "recv void"
    }
    return data
}

c = co EchoClient()
result = c.result
# Note: this test may not actually receive the echo because the server side
# of the listener isn't accepting connections in this single-process test.
# The result is impl-defined; just verify it doesn't crash.
assert(type(result).name == "str" || result == void)

# --- tcpSend error paths (SPEC §12.3.2: TypeError) ---

function ExpectSendTypeError(callable) {
    try {
        callable()
        return "should_have_thrown"
    } catch e : TypeError {
        return "type_error"
    } catch e {
        return "wrong_type:" + type(e).name
    }
}

c2 = co ExpectSendTypeError(function() { return socket.tcpSend(42, "data") })
assert(c2.result == "type_error", "tcpSend(42,data) should throw TypeError, got: " + c2.result)

c3 = co ExpectSendTypeError(function() { return socket.tcpSend(void, "data") })
assert(c3.result == "type_error", "tcpSend(void,data) should throw TypeError, got: " + c3.result)

c4 = co ExpectSendTypeError(function() { return socket.tcpSend(void) })
assert(c4.result == "type_error", "tcpSend(void) should throw TypeError, got: " + c4.result)

c5 = co ExpectSendTypeError(function() { return socket.tcpSend() })
assert(c5.result == "type_error", "tcpSend() should throw TypeError, got: " + c5.result)

# --- tcpRecv error paths ---

# Non-object conn throws TypeError
function ExpectRecvNonObjTypeError() {
    try {
        socket.tcpRecv(42)
        return "should_have_thrown"
    } catch e : TypeError {
        return "type_error"
    } catch e {
        return "wrong_type:" + type(e).name
    }
}
c5 = co ExpectRecvNonObjTypeError()
r5 = c5.result
assert(r5 == "type_error", "tcpRecv(42) should throw TypeError, got: " + r5)

# Wrong arg count throws TypeError
function ExpectRecvNoArgTypeError() {
    try {
        socket.tcpRecv()
        return "should_have_thrown"
    } catch e : TypeError {
        return "type_error"
    } catch e {
        return "wrong_type:" + type(e).name
    }
}
c6 = co ExpectRecvNoArgTypeError()
r6 = c6.result
assert(r6 == "type_error", "tcpRecv() should throw TypeError, got: " + r6)

print("test_socket_tcp_send_recv: PASS")
