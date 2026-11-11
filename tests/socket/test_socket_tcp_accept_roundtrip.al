# Test socket manual listener tcpAccept - SPEC 12.3.2
# Covers: manual=true roundtrip, bidirectional transfer, echo-default
# regression, type errors, timeout, and closed-listener behavior.
import socket
import time

PORT = 19940

# --- manual listener roundtrip: connect, accept, send/recv both ways ---

srv = socket.tcpListen("127.0.0.1", PORT, manual=true)
assert(type(srv).name == "dict", "manual listener handle should be a dict container")

function Client() {
    c = socket.tcpConnect("127.0.0.1", PORT)
    socket.tcpSend(c, "hello")
    r = socket.tcpRecv(c, 3)
    socket.tcpClose(c)
    return r
}

cl = co Client()
time.sleep(0.2)
conn = socket.tcpAccept(srv, 3)
assert(type(conn).name == "dict", "accepted connection should be a dict container")
got = socket.tcpRecv(conn, 3)
assert(got == "hello", "server recv mismatch: " + got)
socket.tcpSend(conn, "echo:" + got)
r = cl.result
assert(r == "echo:hello", "client recv mismatch: " + r)
socket.tcpClose(conn)
# Idempotent close on the accepted connection (same contract as tcpConnect).
socket.tcpClose(conn)

# --- named-argument spelling (RegisterFunctionN) ---

function Client2() {
    c = socket.tcpConnect(host="127.0.0.1", port=PORT)
    socket.tcpSend(c, "named")
    r = socket.tcpRecv(c, 3)
    socket.tcpClose(c)
    return r
}

cl2 = co Client2()
time.sleep(0.2)
conn2 = socket.tcpAccept(listener=srv, timeout=3)
got2 = socket.tcpRecv(conn2, 3)
assert(got2 == "named", "named-arg roundtrip mismatch: " + got2)
socket.tcpSend(conn2, "fine")
assert(cl2.result == "fine", "named-arg client recv mismatch: " + cl2.result)
socket.tcpClose(conn2)

# --- echo default mode unchanged (no manual arg): built-in echo service ---

srvEcho = socket.tcpListen("127.0.0.1", 19941)

function ExpectTypeError(thunk) {
    try {
        thunk()
        return "should_have_thrown"
    } catch e : TypeError {
        return "type_error"
    } catch e {
        return "wrong_type:" + type(e).name
    }
}

function EchoClient() {
    c = socket.tcpConnect("127.0.0.1", 19941)
    socket.tcpSend(c, "ping")
    r = socket.tcpRecv(c, 3)
    socket.tcpClose(c)
    return r
}

e = co EchoClient()
time.sleep(0.5)
assert(e.result == "ping", "echo default mode broken: " + e.result)

# tcpAccept on an echo-mode listener is a TypeError: the built-in echo service
# owns its connections; manual accept would silently steal them.
c3 = co ExpectTypeError(function() { return socket.tcpAccept(srvEcho, 1) })
assert(c3.result == "type_error", "tcpAccept on echo listener should throw TypeError, got: " + c3.result)

socket.udpClose(srvEcho)

# --- tcpAccept type/argument errors ---

c1 = co ExpectTypeError(function() { return socket.tcpAccept(42) })
assert(c1.result == "type_error", "tcpAccept(42) should throw TypeError, got: " + c1.result)

c2 = co ExpectTypeError(function() { return socket.tcpAccept() })
assert(c2.result == "type_error", "tcpAccept without listener should throw TypeError, got: " + c2.result)

# --- timeout: no client within the window -> TimeoutError; listener keeps working ---

t0 = time.monotonic()
try {
    socket.tcpAccept(srv, 0.3)
    assert(false, "accept with no client should have thrown")
} catch e : TimeoutError {
    elapsed = time.monotonic() - t0
    assert(elapsed >= 0.2, %"accept timeout fired too early: {elapsed}")
    assert(e.timeoutSec == 0.3, "timeoutSec attr mismatch")
} catch e {
    assert(false, %"accept timeout threw wrong type: {type(e).name}")
}

# The listener still serves after a timed-out accept.
function Client3() {
    c = socket.tcpConnect("127.0.0.1", PORT)
    socket.tcpSend(c, "after")
    r = socket.tcpRecv(c, 3)
    socket.tcpClose(c)
    return r
}

cl3 = co Client3()
time.sleep(0.2)
conn3 = socket.tcpAccept(srv, 3)
got3 = socket.tcpRecv(conn3, 3)
assert(got3 == "after", "post-timeout accept mismatch: " + got3)
socket.tcpSend(conn3, "alive")
assert(cl3.result == "alive", "post-timeout client recv mismatch: " + cl3.result)
socket.tcpClose(conn3)

socket.udpClose(srv)
# Idempotent listener close.
socket.udpClose(srv)

# --- accept on a closed listener throws ConnectionError ---

try {
    socket.tcpAccept(srv, 1)
    assert(false, "accept on closed listener should have thrown")
} catch e : ConnectionError {
    # expected
} catch e {
    assert(false, "accept on closed listener threw wrong type: " + type(e).name)
}

print("test_socket_tcp_accept_roundtrip: PASS")
