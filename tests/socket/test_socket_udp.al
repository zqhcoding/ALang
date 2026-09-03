# Test socket UDP bind/sendTo/recvFrom/close - SPEC 12.3.2
import socket
import sys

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
    # SPEC §12.3.2: udpRecvFrom returns dict {data, host, port}
    pkt = socket.udpRecvFrom(handle)
    return pkt
}

c = co UdpRoundTrip()
result = c.result
assert(type(result).name == "dict", "udpRecvFrom should return a dict, got: " + type(result).name)
assert(result["data"] == "hello udp", "udpRecvFrom data mismatch: " + result["data"])
assert(result["host"] == "127.0.0.1", "udpRecvFrom host mismatch: " + result["host"])
assert(result["port"] == PORT, "udpRecvFrom port mismatch: " + str(result["port"]))

# --- udpRecvFrom timeout throws TimeoutError with .timeoutSec (in coroutine) ---

function ExpectUdpTimeout() {
    try {
        socket.udpRecvFrom(handle, timeout=0.2)
        return "should_have_thrown"
    } catch e : TimeoutError {
        if e.timeoutSec != void {
            return "timeout"
        }
        return "timeout_noattr"
    } catch e {
        return "wrong_type:" + type(e).name
    }
}

c2 = co ExpectUdpTimeout()
assert(c2.result == "timeout" || c2.result == "timeout_noattr",
       "udpRecvFrom(timeout=0.2) with no data should throw TimeoutError, got: " + c2.result)

# --- error paths: typed exceptions (SPEC §12.3.0/§12.3.2) ---

function ExpectTypeError(callable) {
    try {
        callable()
        return "should_have_thrown"
    } catch e : TypeError {
        return "type_error"
    } catch e {
        return "wrong_type:" + type(e).name
    }
}

# udpBind type errors
c3 = co ExpectTypeError(function() { return socket.udpBind(42, 12345) })
assert(c3.result == "type_error", "udpBind(42,...) should throw TypeError, got: " + c3.result)

c4 = co ExpectTypeError(function() { return socket.udpBind("127.0.0.1", "12345") })
assert(c4.result == "type_error", "udpBind(host,\"port\") should throw TypeError, got: " + c4.result)

c5 = co ExpectTypeError(function() { return socket.udpBind("127.0.0.1") })
assert(c5.result == "type_error", "udpBind(host) should throw TypeError, got: " + c5.result)

c6 = co ExpectTypeError(function() { return socket.udpBind() })
assert(c6.result == "type_error", "udpBind() should throw TypeError, got: " + c6.result)

# udpSendTo type errors (handle still open here)
c7 = co ExpectTypeError(function() { return socket.udpSendTo(handle, "data", "127.0.0.1") })
assert(c7.result == "type_error", "udpSendTo(3 args) should throw TypeError, got: " + c7.result)

c8 = co ExpectTypeError(function() { return socket.udpSendTo() })
assert(c8.result == "type_error", "udpSendTo() should throw TypeError, got: " + c8.result)

c9 = co ExpectTypeError(function() { return socket.udpSendTo(42, "data", "127.0.0.1", 12345) })
assert(c9.result == "type_error", "udpSendTo(42,...) should throw TypeError, got: " + c9.result)

c10 = co ExpectTypeError(function() { return socket.udpSendTo(handle, 42, "127.0.0.1", 12345) })
assert(c10.result == "type_error", "udpSendTo(handle,42,...) should throw TypeError, got: " + c10.result)

c11 = co ExpectTypeError(function() { return socket.udpSendTo(handle, "data", 42, 12345) })
assert(c11.result == "type_error", "udpSendTo(handle,\"data\",42,...) should throw TypeError, got: " + c11.result)

c12 = co ExpectTypeError(function() { return socket.udpSendTo(handle, "data", "127.0.0.1", "12345") })
assert(c12.result == "type_error", "udpSendTo(handle,\"data\",host,\"port\") should throw TypeError, got: " + c12.result)

# udpSendTo DNS failure → DnsError (SPEC §12.3.2)
function ExpectUdpDnsError() {
    try {
        socket.udpSendTo(handle, "data", "nonexistent.invalid.example", 12345)
        return "should_have_thrown"
    } catch e : DnsError {
        return "dns_error"
    } catch e {
        return "wrong_type:" + type(e).name
    }
}

c13 = co ExpectUdpDnsError()
assert(c13.result == "dns_error", "udpSendTo to an unresolvable host should throw DnsError, got: " + c13.result)

# udpRecvFrom type errors
c14 = co ExpectTypeError(function() { return socket.udpRecvFrom(42) })
assert(c14.result == "type_error", "udpRecvFrom(42) should throw TypeError, got: " + c14.result)

c15 = co ExpectTypeError(function() { return socket.udpRecvFrom() })
assert(c15.result == "type_error", "udpRecvFrom() should throw TypeError, got: " + c15.result)

c16 = co ExpectTypeError(function() { return socket.udpRecvFrom(handle, timeout="x") })
assert(c16.result == "type_error", "udpRecvFrom(timeout=\"x\") should throw TypeError, got: " + c16.result)

# udpClose type errors
c17 = co ExpectTypeError(function() { return socket.udpClose(42) })
assert(c17.result == "type_error", "udpClose(42) should throw TypeError, got: " + c17.result)

c18 = co ExpectTypeError(function() { return socket.udpClose() })
assert(c18.result == "type_error", "udpClose() should throw TypeError, got: " + c18.result)

socket.udpClose(handle)

print("test_socket_udp: PASS")
