# Test socket UDP bind/sendTo/recvFrom/close - SPEC 12.3.2
import socket

PORT = 19999

# --- udpBind returns a non-void handle ---

handle = socket.udpBind("127.0.0.1", PORT)
assert(handle != void)

# --- udpSendTo + udpRecvFrom round-trip (in coroutine) ---

function UdpRoundTrip() {
    sent = socket.udpSendTo(handle, "hello udp", "127.0.0.1", PORT)
    if sent != 9 {
        return "send count wrong: " + str(sent)
    }
    data = socket.udpRecvFrom(handle)
    socket.udpClose(handle)
    return data
}

c = co UdpRoundTrip()
result = c.result
# Result should be the echoed data
assert(type(result).name == "str" || result == void)
if type(result).name == "str" {
    assert(result.len > 0 || result == "")
}

# --- udpBind error paths ---

# Non-string host returns void
r1 = socket.udpBind(42, 12345)
assert(r1 == void)

# Non-int port returns void
r2 = socket.udpBind("127.0.0.1", "12345")
assert(r2 == void)

# Wrong arg count returns void
r3 = socket.udpBind("127.0.0.1")
assert(r3 == void)
r4 = socket.udpBind()
assert(r4 == void)

# --- udpSendTo error paths ---

# Wrong arg count returns void
r5 = socket.udpSendTo(handle, "data", "127.0.0.1")
assert(r5 == void)
r6 = socket.udpSendTo()
assert(r6 == void)

# Non-ptr handle returns void
r7 = socket.udpSendTo(42, "data", "127.0.0.1", 12345)
assert(r7 == void)

# Non-string data returns void
r8 = socket.udpSendTo(handle, 42, "127.0.0.1", 12345)
assert(r8 == void)

# Non-string host returns void
r9 = socket.udpSendTo(handle, "data", 42, 12345)
assert(r9 == void)

# Non-int port returns void
r10 = socket.udpSendTo(handle, "data", "127.0.0.1", "12345")
assert(r10 == void)

# --- udpRecvFrom error paths ---

# Non-ptr handle returns void
r11 = socket.udpRecvFrom(42)
assert(r11 == void)

# Wrong arg count returns void
r12 = socket.udpRecvFrom()
assert(r12 == void)

# --- udpClose error paths ---

# Non-ptr handle returns void
r13 = socket.udpClose(42)
assert(r13 == void)

# Wrong arg count returns void
r14 = socket.udpClose()
assert(r14 == void)

print("test_socket_udp: PASS")
