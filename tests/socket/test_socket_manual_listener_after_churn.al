#!al
# Guard: manual-mode tcpListen keeps delivering events after prior
# connection churn. The ticket's two starvation shapes:
#   A - the acceptor parks first, the client connects and sends afterwards;
#       accept wakes and delivers the connection, but the following recv
#       starves although the client's send already returned.
#   B - the client connects before the acceptor parks; the queued connection
#       is never delivered and tcpAccept times out.
# The churn phase rebuilds the guard context the ticket names: refused
# dials, listeners opened and closed, and short connect/accept/send/close
# rounds in the same process. The single-worker round (AL_CO_MN=0) is the
# deterministic amplifier for both shapes.
import socket
import sys
import time
import os

failures = ""
base = 19860 + int(os.pid() % 40)

# ---- churn phase -------------------------------------------------------------
# Refused dial: the error-path context the ticket names.
try {
    socket.tcpConnect("127.0.0.1", 65535, 0.3)
} catch e {
    # refused, or a timeout where the stack drops the SYN - both fine
}

# Listeners opened and closed with clients hammering them.
function ChurnClient(port, payload) {
    c = socket.tcpConnect("127.0.0.1", port, 2.0)
    socket.tcpSend(c, payload)
    socket.tcpClose(c)
}

for attempt : range(3) {
    churnPort = base + attempt
    churn = socket.tcpListen("127.0.0.1", churnPort, manual=true)
    clients = []
    for i : range(4) {
        clients.append(co ChurnClient(churnPort, "churn" + str(i)))
    }
    time.sleep(0.05)
    for cl : clients {
        cl.wait(2000)
    }
    socket.udpClose(churn)
}

# One accepted short connection that is closed right after its transfer.
shortPort = base + 5
shortListener = socket.tcpListen("127.0.0.1", shortPort, manual=true)
shortSender = co ChurnClient(shortPort, "short0")
time.sleep(0.15)
shortConn = socket.tcpAccept(shortListener, 2.0)
socket.tcpRecv(shortConn, 2.0)
socket.tcpClose(shortConn)
shortSender.wait(2000)
socket.udpClose(shortListener)

# ---- shape A: acceptor parks first, client connects and sends after ----------
function ShapeAAcceptor(l) {
    conn = socket.tcpAccept(l, 5.0)
    data = socket.tcpRecv(conn, 5.0)
    socket.tcpClose(conn)
    return data
}

for round : range(3) {
    portA = base + 10 + round
    listenerA = socket.tcpListen("127.0.0.1", portA, manual=true)
    acc = co ShapeAAcceptor(listenerA)
    time.sleep(0.2)
    c = socket.tcpConnect("127.0.0.1", portA, 2.0)
    sent = socket.tcpSend(c, "shapeA" + str(round))
    assert(sent >= 6, "the client send must complete, got " + str(sent))
    data = acc.wait(8000)
    if data != "shapeA" + str(round) {
        failures += %"shape A round {round}: recv starved or corrupted, got {str(data)}; "
    }
    socket.tcpClose(c)
    socket.udpClose(listenerA)
}

# ---- shape B: client connects before the acceptor parks ----------------------
for round : range(3) {
    portB = base + 20 + round
    listenerB = socket.tcpListen("127.0.0.1", portB, manual=true)
    c = socket.tcpConnect("127.0.0.1", portB, 2.0)
    sent = socket.tcpSend(c, "shapeB" + str(round))
    assert(sent >= 6, "the client send must complete, got " + str(sent))
    time.sleep(0.2)
    conn = socket.tcpAccept(listenerB, 5.0)
    data = socket.tcpRecv(conn, 5.0)
    if data != "shapeB" + str(round) {
        failures += %"shape B round {round}: queued connection not delivered, got {str(data)}; "
    }
    socket.tcpClose(conn)
    socket.tcpClose(c)
    socket.udpClose(listenerB)
}

assert(failures == "", failures)
<: "test_socket_manual_listener_after_churn: PASS"
