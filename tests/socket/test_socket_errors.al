# Test socket error paths - SPEC 12.3.2
# All socket functions throw TypeError on type mismatch / wrong arg count
# (SPEC §12.3.0 general convention). Typed-catch guards throughout: every
# expectation asserts BOTH that the right exception type fired AND that no
# silent void was returned.
import socket
import sys

# --- dnsResolve error paths (SPEC §12.3.2: TypeError) ---

function ExpectDnsTypeError(callable) {
    try {
        callable()
        return "should_have_thrown"
    } catch e : TypeError {
        return "type_error"
    } catch e {
        return "wrong_type:" + type(e).name
    }
}

c1 = co ExpectDnsTypeError(function() { return socket.dnsResolve(42) })
assert(c1.result == "type_error", "dnsResolve(42) should throw TypeError, got: " + c1.result)

c2 = co ExpectDnsTypeError(function() { return socket.dnsResolve(void) })
assert(c2.result == "type_error", "dnsResolve(void) should throw TypeError, got: " + c2.result)

c3 = co ExpectDnsTypeError(function() { return socket.dnsResolve(true) })
assert(c3.result == "type_error", "dnsResolve(true) should throw TypeError, got: " + c3.result)

c4 = co ExpectDnsTypeError(function() { return socket.dnsResolve([1, 2]) })
assert(c4.result == "type_error", "dnsResolve([1,2]) should throw TypeError, got: " + c4.result)

c5 = co ExpectDnsTypeError(function() { return socket.dnsResolve() })
assert(c5.result == "type_error", "dnsResolve() should throw TypeError, got: " + c5.result)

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

c6 = co ExpectListenTypeError(function() { return socket.tcpListen(42, 8080) })
assert(c6.result == "type_error", "tcpListen(42,8080) should throw TypeError, got: " + c6.result)

c7 = co ExpectListenTypeError(function() { return socket.tcpListen("127.0.0.1", "8080") })
assert(c7.result == "type_error", "tcpListen(host,\"8080\") should throw TypeError, got: " + c7.result)

c8 = co ExpectListenTypeError(function() { return socket.tcpListen("127.0.0.1") })
assert(c8.result == "type_error", "tcpListen(host) should throw TypeError, got: " + c8.result)

c9 = co ExpectListenTypeError(function() { return socket.tcpListen() })
assert(c9.result == "type_error", "tcpListen() should throw TypeError, got: " + c9.result)

# --- tcpConnect error paths (SPEC §12.3.2: TypeError) ---

function ExpectConnectTypeError(callable) {
    try {
        callable()
        return "should_have_thrown"
    } catch e : TypeError {
        return "type_error"
    } catch e {
        return "wrong_type:" + type(e).name
    }
}

c10 = co ExpectConnectTypeError(function() { return socket.tcpConnect(42, 8080) })
assert(c10.result == "type_error", "tcpConnect(42,8080) should throw TypeError, got: " + c10.result)

c11 = co ExpectConnectTypeError(function() { return socket.tcpConnect("127.0.0.1", "8080") })
assert(c11.result == "type_error", "tcpConnect(host,\"8080\") should throw TypeError, got: " + c11.result)

c12 = co ExpectConnectTypeError(function() { return socket.tcpConnect("127.0.0.1") })
assert(c12.result == "type_error", "tcpConnect(host) should throw TypeError, got: " + c12.result)

c13 = co ExpectConnectTypeError(function() { return socket.tcpConnect() })
assert(c13.result == "type_error", "tcpConnect() should throw TypeError, got: " + c13.result)

# --- tcpSend error paths (SPEC §12.3.2: TypeError; BrokenPipeError on dead conn) ---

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

c14 = co ExpectSendTypeError(function() { return socket.tcpSend(42, "data") })
assert(c14.result == "type_error", "tcpSend(42,data) should throw TypeError, got: " + c14.result)

c15 = co ExpectSendTypeError(function() { return socket.tcpSend(void, "data") })
assert(c15.result == "type_error", "tcpSend(void,data) should throw TypeError, got: " + c15.result)

c16 = co ExpectSendTypeError(function() { return socket.tcpSend(void) })
assert(c16.result == "type_error", "tcpSend(void) should throw TypeError, got: " + c16.result)

c17 = co ExpectSendTypeError(function() { return socket.tcpSend() })
assert(c17.result == "type_error", "tcpSend() should throw TypeError, got: " + c17.result)

# --- tcpRecv error paths (SPEC §12.3.2: TypeError) ---

function ExpectRecvTypeError(callable) {
    try {
        callable()
        return "should_have_thrown"
    } catch e : TypeError {
        return "type_error"
    } catch e {
        return "wrong_type:" + type(e).name
    }
}

c18 = co ExpectRecvTypeError(function() { return socket.tcpRecv(42) })
assert(c18.result == "type_error", "tcpRecv(42) should throw TypeError, got: " + c18.result)

c19 = co ExpectRecvTypeError(function() { return socket.tcpRecv() })
assert(c19.result == "type_error", "tcpRecv() should throw TypeError, got: " + c19.result)

# --- tcpClose error paths (SPEC §12.3.2 + §12.3.0: TypeError) ---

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

c20 = co ExpectTcpCloseTypeError(function() { return socket.tcpClose(42) })
assert(c20.result == "type_error", "tcpClose(42) should throw TypeError, got: " + c20.result)

c21 = co ExpectTcpCloseTypeError(function() { return socket.tcpClose() })
assert(c21.result == "type_error", "tcpClose() should throw TypeError, got: " + c21.result)

# --- udpBind error paths (SPEC §12.3.2: TypeError) ---

function ExpectUdpBindTypeError(callable) {
    try {
        callable()
        return "should_have_thrown"
    } catch e : TypeError {
        return "type_error"
    } catch e {
        return "wrong_type:" + type(e).name
    }
}

c22 = co ExpectUdpBindTypeError(function() { return socket.udpBind(42, 8080) })
assert(c22.result == "type_error", "udpBind(42,8080) should throw TypeError, got: " + c22.result)

c23 = co ExpectUdpBindTypeError(function() { return socket.udpBind("127.0.0.1", "8080") })
assert(c23.result == "type_error", "udpBind(host,\"8080\") should throw TypeError, got: " + c23.result)

c24 = co ExpectUdpBindTypeError(function() { return socket.udpBind("127.0.0.1") })
assert(c24.result == "type_error", "udpBind(host) should throw TypeError, got: " + c24.result)

c25 = co ExpectUdpBindTypeError(function() { return socket.udpBind() })
assert(c25.result == "type_error", "udpBind() should throw TypeError, got: " + c25.result)

# --- udpSendTo error paths (SPEC §12.3.2: TypeError; OSError on closed handle) ---

function ExpectUdpSendTypeError(callable) {
    try {
        callable()
        return "should_have_thrown"
    } catch e : TypeError {
        return "type_error"
    } catch e {
        return "wrong_type:" + type(e).name
    }
}

c26 = co ExpectUdpSendTypeError(function() { return socket.udpSendTo(42, "data", "127.0.0.1", 8080) })
assert(c26.result == "type_error", "udpSendTo(42,...) should throw TypeError, got: " + c26.result)

c27 = co ExpectUdpSendTypeError(function() { return socket.udpSendTo(void, "data", "127.0.0.1", 8080) })
assert(c27.result == "type_error", "udpSendTo(void,...) should throw TypeError, got: " + c27.result)

c28 = co ExpectUdpSendTypeError(function() { return socket.udpSendTo(void, "data", "127.0.0.1") })
assert(c28.result == "type_error", "udpSendTo(3 args) should throw TypeError, got: " + c28.result)

c29 = co ExpectUdpSendTypeError(function() { return socket.udpSendTo() })
assert(c29.result == "type_error", "udpSendTo() should throw TypeError, got: " + c29.result)

# --- udpRecvFrom error paths (SPEC §12.3.2: TypeError) ---

function ExpectUdpRecvTypeError(callable) {
    try {
        callable()
        return "should_have_thrown"
    } catch e : TypeError {
        return "type_error"
    } catch e {
        return "wrong_type:" + type(e).name
    }
}

c30 = co ExpectUdpRecvTypeError(function() { return socket.udpRecvFrom(42) })
assert(c30.result == "type_error", "udpRecvFrom(42) should throw TypeError, got: " + c30.result)

c31 = co ExpectUdpRecvTypeError(function() { return socket.udpRecvFrom() })
assert(c31.result == "type_error", "udpRecvFrom() should throw TypeError, got: " + c31.result)

c31b = co ExpectUdpRecvTypeError(function() { return socket.udpRecvFrom(void, timeout=1) })
assert(c31b.result == "type_error", "udpRecvFrom(void,timeout=1) should throw TypeError, got: " + c31b.result)

# --- udpClose error paths (SPEC §12.3.2 + §12.3.0: TypeError) ---

function ExpectUdpCloseTypeError(callable) {
    try {
        callable()
        return "should_have_thrown"
    } catch e : TypeError {
        return "type_error"
    } catch e {
        return "wrong_type:" + type(e).name
    }
}

c32 = co ExpectUdpCloseTypeError(function() { return socket.udpClose(42) })
assert(c32.result == "type_error", "udpClose(42) should throw TypeError, got: " + c32.result)

c33 = co ExpectUdpCloseTypeError(function() { return socket.udpClose() })
assert(c33.result == "type_error", "udpClose() should throw TypeError, got: " + c33.result)

# --- port-in-use: bind failure throws OSError with .errno (SPEC §12.3.2) ---
# POSIX: a second tcpListen on a port held by a live listener in this process
# fails with EADDRINUSE. Windows SO_REUSEADDR semantics allow the duplicate
# bind (see SPEC platform-difference note), so Windows only requires that the
# call either succeeds or throws OSError.
listener = socket.tcpListen("127.0.0.1", 20701)
assert(listener != void, "first tcpListen on 20701 must succeed")

function TryBindInUse() {
    try {
        h = socket.tcpListen("127.0.0.1", 20701)
        if h != void {
            socket.udpClose(h)
        }
        return "bound"
    } catch e : OSError {
        return "oserror:" + str(e.errno)
    } catch e {
        return "wrong_type:" + type(e).name
    }
}

c34 = co TryBindInUse()
if sys.platform == "windows" {
    assert(c34.result == "bound" || c34.result.startsWith("oserror:"),
           "Windows second bind: expected success or OSError, got: " + c34.result)
} else {
    assert(c34.result.startsWith("oserror:"), "POSIX second bind on 20701 should throw OSError, got: " + c34.result)
}
socket.udpClose(listener)

print("test_socket_errors: PASS")
