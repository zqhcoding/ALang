# Test socket manual listener pending queue + close-wake - SPEC 12.3.2
# Covers: connections arriving before tcpAccept are queued (not lost);
# multiple sequential clients; a parked accept woken by listener close.
import socket
import time

PORT = 19950

srv = socket.tcpListen("127.0.0.1", PORT, manual=true)

# --- pending queue: client connects BEFORE the server calls tcpAccept ---

function Client() {
    c = socket.tcpConnect("127.0.0.1", PORT)
    socket.tcpSend(c, "queued")
    r = socket.tcpRecv(c, 3)
    socket.tcpClose(c)
    return r
}

cl = co Client()
# Give the connection time to arrive and be queued while nobody accepts.
time.sleep(0.3)
conn = socket.tcpAccept(srv, 3)
got = socket.tcpRecv(conn, 3)
assert(got == "queued", "pending connection lost or corrupted: " + got)
socket.tcpSend(conn, "drained")
assert(cl.result == "drained", "pending client recv mismatch: " + cl.result)
socket.tcpClose(conn)

# --- multiple sequential clients on one listener ---

function MultiClient(n) {
    c = socket.tcpConnect("127.0.0.1", PORT)
    socket.tcpSend(c, "m" + n)
    r = socket.tcpRecv(c, 3)
    socket.tcpClose(c)
    return r
}

clA = co MultiClient("a")
time.sleep(0.2)
connA = socket.tcpAccept(srv, 3)
socket.tcpSend(connA, socket.tcpRecv(connA, 3))
socket.tcpClose(connA)
assert(clA.result == "ma", "first client mismatch: " + clA.result)

clB = co MultiClient("b")
time.sleep(0.2)
connB = socket.tcpAccept(srv, 3)
socket.tcpSend(connB, socket.tcpRecv(connB, 3))
socket.tcpClose(connB)
assert(clB.result == "mb", "second client mismatch: " + clB.result)

# --- a parked accept is woken when the listener closes ---

srv2 = socket.tcpListen("127.0.0.1", 19951, manual=true)

function ParkedAccept() {
    try {
        socket.tcpAccept(srv2, 5)
        return "unexpected_success"
    } catch e : ConnectionError {
        return "woken_closed"
    } catch e {
        return "wrong:" + type(e).name
    }
}

parker = co ParkedAccept()
time.sleep(0.3)
socket.udpClose(srv2)
r = parker.result
assert(r == "woken_closed", "parked accept not woken by close: " + r)

# A connection arriving AFTER a timed-out accept (and before the next one)
# is queued, not lost: the abandoned park must not swallow it.
srv3 = socket.tcpListen("127.0.0.1", 19952, manual=true)
function LateClient() {
    # Connect well after the accept's timeout window has elapsed.
    time.sleep(0.15)
    c = socket.tcpConnect("127.0.0.1", 19952)
    socket.tcpSend(c, "late")
    r = socket.tcpRecv(c, 3)
    socket.tcpClose(c)
    return r
}
lateCo = co LateClient()
try {
    socket.tcpAccept(srv3, 0.05)
    assert(false, "expected timeout")
} catch e : TimeoutError {
    # expected: no client yet; the client connects while we unwind here
}
connLate = socket.tcpAccept(srv3, 3)
gotLate = socket.tcpRecv(connLate, 3)
assert(gotLate == "late", "connection lost across accept timeout: " + gotLate)
socket.tcpSend(connLate, "found")
assert(lateCo.result == "found", "late client recv mismatch: " + lateCo.result)
socket.tcpClose(connLate)
socket.udpClose(srv3)

socket.udpClose(srv)
print("test_socket_tcp_accept_pending: PASS")
