# Test socket error paths - SPEC 12.3.2
# All socket functions return void on type mismatch / wrong arg count.
# All socket I/O requires coroutine context (`co`); these tests just
# verify type/arg-count validation, which is sync.
import socket

# --- dnsResolve error paths ---

# Non-string / void / wrong-arg-count now throw TypeError (SPEC §12.3.2)

function ExpectDnsTypeError() {
    try {
        socket.dnsResolve(42)
        return "should_have_thrown"
    } catch e : TypeError {
        return "type_error"
    } catch e {
        return "wrong_type:" + type(e).name
    }
}

c1 = co ExpectDnsTypeError()
assert(c1.result == "type_error", "dnsResolve(42) should throw TypeError, got: " + c1.result)

function ExpectDnsVoidTypeError() {
    try {
        socket.dnsResolve(void)
        return "should_have_thrown"
    } catch e : TypeError {
        return "type_error"
    } catch e {
        return "wrong_type:" + type(e).name
    }
}

c2 = co ExpectDnsVoidTypeError()
assert(c2.result == "type_error", "dnsResolve(void) should throw TypeError, got: " + c2.result)

function ExpectDnsBoolTypeError() {
    try {
        socket.dnsResolve(true)
        return "should_have_thrown"
    } catch e : TypeError {
        return "type_error"
    } catch e {
        return "wrong_type:" + type(e).name
    }
}

c3 = co ExpectDnsBoolTypeError()
assert(c3.result == "type_error", "dnsResolve(true) should throw TypeError, got: " + c3.result)

function ExpectDnsListTypeError() {
    try {
        socket.dnsResolve([1, 2])
        return "should_have_thrown"
    } catch e : TypeError {
        return "type_error"
    } catch e {
        return "wrong_type:" + type(e).name
    }
}

c4 = co ExpectDnsListTypeError()
assert(c4.result == "type_error", "dnsResolve([1,2]) should throw TypeError, got: " + c4.result)

function ExpectDnsNoArgTypeError() {
    try {
        socket.dnsResolve()
        return "should_have_thrown"
    } catch e : TypeError {
        return "type_error"
    } catch e {
        return "wrong_type:" + type(e).name
    }
}

c5 = co ExpectDnsNoArgTypeError()
assert(c5.result == "type_error", "dnsResolve() should throw TypeError, got: " + c5.result)

# --- tcpListen error paths ---

# Non-string host returns void
r6 = socket.tcpListen(42, 8080)
assert(r6 == void)

# Non-int port returns void
r7 = socket.tcpListen("127.0.0.1", "8080")
assert(r7 == void)

# Wrong arg count returns void
r8 = socket.tcpListen("127.0.0.1")
assert(r8 == void)
r9 = socket.tcpListen()
assert(r9 == void)

# Invalid port range (negative or too large) — impl-defined; may bind or return void
# Don't assert specific behavior, just verify no crash
try {
    socket.tcpListen("127.0.0.1", -1)
} catch e {
    # Throws are acceptable
    assert(true)
}

# --- tcpConnect error paths ---

# Non-string host throws TypeError
function ExpectConnectNonStrTypeError() {
    try {
        socket.tcpConnect(42, 8080)
        return "should_have_thrown"
    } catch e : TypeError {
        return "type_error"
    } catch e {
        return "wrong_type:" + type(e).name
    }
}
c10 = co ExpectConnectNonStrTypeError()
assert(c10.result == "type_error", "tcpConnect(42,8080) should throw TypeError, got: " + c10.result)

# Non-int port throws TypeError
function ExpectConnectNonIntPortTypeError() {
    try {
        socket.tcpConnect("127.0.0.1", "8080")
        return "should_have_thrown"
    } catch e : TypeError {
        return "type_error"
    } catch e {
        return "wrong_type:" + type(e).name
    }
}
c11 = co ExpectConnectNonIntPortTypeError()
assert(c11.result == "type_error", "tcpConnect(host,\"8080\") should throw TypeError, got: " + c11.result)

# Wrong arg count throws TypeError
function ExpectConnectNoArgTypeError() {
    try {
        socket.tcpConnect("127.0.0.1")
        return "should_have_thrown"
    } catch e : TypeError {
        return "type_error"
    } catch e {
        return "wrong_type:" + type(e).name
    }
}
c12 = co ExpectConnectNoArgTypeError()
assert(c12.result == "type_error", "tcpConnect(host) should throw TypeError, got: " + c12.result)

function ExpectConnectZeroArgTypeError() {
    try {
        socket.tcpConnect()
        return "should_have_thrown"
    } catch e : TypeError {
        return "type_error"
    } catch e {
        return "wrong_type:" + type(e).name
    }
}
c13 = co ExpectConnectZeroArgTypeError()
assert(c13.result == "type_error", "tcpConnect() should throw TypeError, got: " + c13.result)

# --- tcpSend error paths ---

# Non-object conn returns void
r14 = socket.tcpSend(42, "data")
assert(r14 == void)

# Non-string data returns void (or 0)
r15 = socket.tcpSend(void, "data")
assert(r15 == void)

# Wrong arg count returns void
r16 = socket.tcpSend(void)
assert(r16 == void)
r17 = socket.tcpSend()
assert(r17 == void)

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
c18 = co ExpectRecvNonObjTypeError()
assert(c18.result == "type_error", "tcpRecv(42) should throw TypeError, got: " + c18.result)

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
c19 = co ExpectRecvNoArgTypeError()
assert(c19.result == "type_error", "tcpRecv() should throw TypeError, got: " + c19.result)

# --- tcpClose error paths ---

# Non-object conn returns void
r20 = socket.tcpClose(42)
assert(r20 == void)

# Wrong arg count returns void
r21 = socket.tcpClose()
assert(r21 == void)

# --- udpBind error paths ---

# Non-string host returns void
r22 = socket.udpBind(42, 8080)
assert(r22 == void)

# Non-int port returns void
r23 = socket.udpBind("127.0.0.1", "8080")
assert(r23 == void)

# Wrong arg count returns void
r24 = socket.udpBind("127.0.0.1")
assert(r24 == void)
r25 = socket.udpBind()
assert(r25 == void)

# --- udpSendTo error paths ---

# Wrong types return void
r26 = socket.udpSendTo(42, "data", "127.0.0.1", 8080)
assert(r26 == void)
r27 = socket.udpSendTo(void, "data", "127.0.0.1", 8080)
assert(r27 == void)

# Wrong arg count returns void
r28 = socket.udpSendTo(void, "data", "127.0.0.1")
assert(r28 == void)
r29 = socket.udpSendTo()
assert(r29 == void)

# --- udpRecvFrom error paths ---

# Non-ptr handle returns void
r30 = socket.udpRecvFrom(42)
assert(r30 == void)

# Wrong arg count returns void
r31 = socket.udpRecvFrom()
assert(r31 == void)

# --- udpClose error paths ---

# Non-ptr handle returns void
r32 = socket.udpClose(42)
assert(r32 == void)

# Wrong arg count returns void
r33 = socket.udpClose()
assert(r33 == void)

print("test_socket_errors: PASS")
