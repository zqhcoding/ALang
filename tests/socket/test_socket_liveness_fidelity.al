#!al
# Guard: socket liveness and fidelity family.
#   1. close race: a cross-coroutine tcpClose must wake a parked
#      tcpRecvBytes (ConnectionError), never park it forever.
#   2. early data: a server sending immediately on accept must have its
#      bytes delivered to the client's first recv (no loss, no stale
#      connect-callback dispatch), including the send-then-close shape.
#   3. echo fidelity: a 4MB exchange through the default echo service
#      returns byte-identical (short writes and EAGAIN must buffer, not
#      truncate or kill the connection).
#   4. port validation: out-of-range ports throw TypeError instead of
#      wrapping at the htons boundary (70000 dialing 4464).
#   5. send after peer death reports a typed error; the process survives
#      (Linux discriminates via MSG_NOSIGNAL, macOS via SO_NOSIGPIPE).
import socket
import sys
import time

# ---- 1. close race wakes a parked tcpRecvBytes ------------------------------
closedFlag = {"woke": "", "done": false}
function RecvBytesTask(conn) {
    try {
        socket.tcpRecvBytes(conn, 4096, 30)
        closedFlag["woke"] = "data"
    } catch e : ConnectionError {
        closedFlag["woke"] = "ConnectionError"
    } catch e {
        closedFlag["woke"] = "other:" + type(e).name
    }
    closedFlag["done"] = true
    return void
}

srv = socket.tcpListen("127.0.0.1", 19030, manual=true)
c = socket.tcpConnect("127.0.0.1", 19030)
conn = socket.tcpAccept(srv, 3)
task = co RecvBytesTask(c)
time.sleep(0.3)
assert(closedFlag["done"] == false, "recvBytes must still be parked before the close")
socket.tcpClose(c)
deadline = time.monotonic() + 5.0
while !closedFlag["done"] && time.monotonic() < deadline {
    time.sleep(0.05)
}
assert(closedFlag["done"], "tcpClose must wake the parked tcpRecvBytes (hang guard)")
assert(closedFlag["woke"] == "ConnectionError", %"parked recvBytes must end with ConnectionError, got {closedFlag["woke"]}")
socket.tcpClose(conn)
socket.udpClose(srv)

# ---- 2. early data: sent before the client's first recv ---------------------
function EarlyServer(port, thenClose) {
    l = socket.tcpListen("127.0.0.1", port, manual=true)
    conn = socket.tcpAccept(l, 5)
    socket.tcpSend(conn, "early-hello")
    if thenClose {
        socket.tcpClose(conn)
    }
    socket.udpClose(l)
    return "served"
}

for round : range(3) {
    thenClose = round == 2
    port = 19041 + round
    srvCo = co EarlyServer(port, thenClose)
    time.sleep(0.15)
    c2 = socket.tcpConnect("127.0.0.1", port)
    got = ""
    if !thenClose {
        got = socket.tcpRecv(c2, 4096)
        assert(got == "early-hello", %"early data must reach the first recv, got [{got}]")
    } else {
        # send-then-close: the first recv returns the bytes or a clean EOF,
        # never garbage or a crash
        got = socket.tcpRecv(c2, 4096)
        assert(got == "early-hello" || got == "", %"send+close round must deliver data or clean EOF, got [{got}]")
    }
    socket.tcpClose(c2)
    assert(srvCo.wait(5000) == "served", "early server coroutine must complete")
}

# ---- 3. echo fidelity: 4MB through the default echo service -----------------
echoPort = 19060
srvEcho = socket.tcpListen("127.0.0.1", echoPort)
c3 = socket.tcpConnect("127.0.0.1", echoPort)
# tcpSend has partial-send semantics (SPEC): the caller loops on the
# remainder. The payload is pure ASCII, so code-point offsets are byte
# offsets and str slicing carries the remainder exactly.
block = ""
for i : range(4096) {
    block = block + "0123456789abcdef"  # 64KB
}
want = ""
for i : range(64) {
    want = want + block  # 4MB
}
total = 0
received = b""  # drains during the send loop accumulate here
for i : range(64) {
    off = 0
    while off < block.len {
        n = socket.tcpSend(c3, block[off:])
        off = off + n
        if n == 0 {
            # Send buffer full: drain the echo side so the service can make
            # progress (loopback buffers are smaller on some platforms).
            try {
                part = socket.tcpRecvBytes(c3, 65536, 0.5)
                received = received + part
            } catch e : TimeoutError {
                time.sleep(0.005)
            }
        }
    }
    total = total + block.len
}
assert(total == 64 * 65536, %"echo client sent all bytes, sent {total}")
for i : range(4096) {
    part = socket.tcpRecvBytes(c3, 65536, 20)
    if part.len == 0 {
        break
    }
    received = received + part
    if received.len >= total {
        break
    }
}
assert(received.len == total, %"echo must return every byte, got {received.len} of {total}")
got = str(received)
assert(got == want, "echo content must be byte-identical over the whole 4MB")
assert(got.find("0123456789abcdef", total - 16) == total - 16, "echo tail must survive (short writes must not lose the last bytes)")
socket.tcpClose(c3)
socket.udpClose(srvEcho)

# ---- 4. port validation ------------------------------------------------------
function ExpectTypeError(thunk) {
    try {
        thunk()
        return false
    } catch e : TypeError {
        return true
    }
}
assert(ExpectTypeError(function() { return socket.tcpConnect("127.0.0.1", 0) }), "tcpConnect port 0 must raise TypeError")
assert(ExpectTypeError(function() { return socket.tcpConnect("127.0.0.1", 70000) }), "tcpConnect port 70000 must raise TypeError")
assert(ExpectTypeError(function() { return socket.tcpConnect("127.0.0.1", -1) }), "tcpConnect port -1 must raise TypeError")
assert(ExpectTypeError(function() { return socket.tcpListen("127.0.0.1", 70000) }), "tcpListen port 70000 must raise TypeError")
assert(ExpectTypeError(function() { return socket.udpBind("127.0.0.1", 70000) }), "udpBind port 70000 must raise TypeError")

u = socket.udpBind("127.0.0.1", 19070)
assert(ExpectTypeError(function() { return socket.udpSendTo(u, "x", "127.0.0.1", 70000) }), "udpSendTo port 70000 must raise TypeError")
socket.udpClose(u)

# ---- 5. send after peer death: typed error, process survives ----------------
function DeathServer(port) {
    l = socket.tcpListen("127.0.0.1", port, manual=true)
    conn = socket.tcpAccept(l, 5)
    # Close immediately: the client's next send hits a dead peer.
    socket.tcpClose(conn)
    socket.udpClose(l)
    return "served"
}
deathPort = 19080
srvCo = co DeathServer(deathPort)
time.sleep(0.15)
c4 = socket.tcpConnect("127.0.0.1", deathPort)
assert(srvCo.wait(5000) == "served", "death server must complete")
outcome = "alive"
try {
    for i : range(8) {
        socket.tcpSend(c4, "payload-after-death")
        time.sleep(0.02)
    }
} catch e {
    outcome = type(e).name
}
socket.tcpClose(c4)
assert(outcome != "alive", %"send after peer death must surface a typed error, got none")
assert(outcome == "BrokenPipeError" || outcome == "ConnectionResetError", %"unexpected error type: {outcome}")
<: "send-after-death error type: " + outcome

print("PASS socket liveness and fidelity")
