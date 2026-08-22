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
    return "closed"
}

c = co ConnectAndClose()
result = c.result
assert(result == "closed")

# --- tcpClose returns void (always) ---

# Note: tcpClose always returns void per impl, even on closed/invalid conn
# (it just no-ops in that case)

# Non-object conn returns void
r1 = socket.tcpClose(42)
assert(r1 == void)

# Wrong arg count returns void
r2 = socket.tcpClose()
assert(r2 == void)

# Close on a non-connection object (e.g., a dict) returns void
r3 = socket.tcpClose({"key": "value"})
assert(r3 == void)

print("test_socket_tcp_close: PASS")
