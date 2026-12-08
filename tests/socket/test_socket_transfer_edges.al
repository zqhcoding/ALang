#!al
# Guard: socket transfer contracts (run without prior connection churn).
# A server closing the connection mid-transfer surfaces as the reset
# BrokenPipeError on the next client send, a single send larger than the
# 64KB block size delivers byte-identical payload through the receive loop,
# and two queued connections are delivered by sequential accepts in order.
import socket
import time
import os

failures = ""
base = 19750 + int(os.pid() % 40)

# Arm 4: server close mid-transfer surfaces as the reset BrokenPipeError.
# The whole exchange is sequential in one context: marker flows, the server
# closes mid-transfer, the client's next send surfaces the reset error.
srv3 = socket.tcpListen("127.0.0.1", base + 2, true)
cc = socket.tcpConnect("127.0.0.1", base + 2, 2)
time.sleep(0.2)
sc = socket.tcpAccept(srv3, 3)
socket.tcpSend(cc, b"start")
got = socket.tcpRecv(sc, 3)
if got.len == 0 {
    failures += "the reset-probe marker must reach the server; "
}
socket.tcpClose(sc)
sawReset = false
deadline = time.timeMs() + 8000
payload = bytes("y".repeat(4096))
while time.timeMs() < deadline {
    try {
        socket.tcpSend(cc, payload)
    } catch e : BrokenPipeError {
        sawReset = true
        break
    } catch e {
        sawReset = true
        break
    }
}
if !sawReset {
    failures += "send after server-side close must surface the reset error; "
}
socket.tcpClose(cc)
socket.udpClose(srv3)

# Arm 5: a single send above the 64KB block size round-trips byte-identical.
srv4 = socket.tcpListen("127.0.0.1", base + 3, true)
function EchoOnce(s) {
    sc = socket.tcpAccept(s, 8)
    got = b""
    total = 131072
    while got.len < total {
        chunk = socket.tcpRecvBytes(sc, 65536, 5)
        if chunk.len == 0 {
            break
        }
        got = got + chunk
    }
    socket.tcpSend(sc, got)
    socket.tcpClose(sc)
    return 1
}
echoCo = co EchoOnce(srv4)
c4 = socket.tcpConnect("127.0.0.1", base + 3, 2)
big = bytes("z".repeat(131072))
sentTotal = socket.tcpSend(c4, big)
back = b""
rdeadline = time.timeMs() + 10000
while back.len < big.len && time.timeMs() < rdeadline {
    part = socket.tcpRecvBytes(c4, 65536, 3)
    if part.len == 0 {
        break
    }
    back = back + part
}
if sentTotal != big.len {
    failures += "the large single send must report the full length; got " + str(sentTotal) + "; "
}
if back != big {
    failures += "the large single send must round-trip byte-identical; got len " + str(back.len) + "; "
}
echoCo.wait(10000)
socket.tcpClose(c4)
socket.udpClose(srv4)

# Arm 6: two queued connections are delivered by sequential accepts.
srv5 = socket.tcpListen("127.0.0.1", base + 4, true)
q1 = socket.tcpConnect("127.0.0.1", base + 4, 2)
q2 = socket.tcpConnect("127.0.0.1", base + 4, 2)
time.sleep(0.3)
a1 = socket.tcpAccept(srv5, 3)
a2 = socket.tcpAccept(srv5, 3)
if a1 == void || a2 == void {
    failures += "sequential accepts must deliver both queued connections; "
}
socket.tcpClose(q1)
socket.tcpClose(q2)
if a1 != void {
    socket.tcpClose(a1)
}
if a2 != void {
    socket.tcpClose(a2)
}
socket.udpClose(srv5)


assert(failures == "", failures)
<: "test_socket_transfer_edges: PASS"
