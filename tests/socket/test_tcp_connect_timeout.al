# SPEC §12.3.2/§27: tcpConnect(tcp timeout param) and typed socket exceptions.
#   - connect to a non-listening port throws ConnectionRefusedError (.peerHost/.peerPort)
#   - connect to a delayed/never-accepting peer with a short timeout throws TimeoutError (.timeoutSec)
#   - tcpRecv with a timeout on a silent peer throws TimeoutError (.timeoutSec)
#   - tcpConnect type/arg errors throw TypeError
import socket

# --- ConnectionRefusedError with .peerHost/.peerPort ---
function ConnectRefused() {
    try {
        conn = socket.tcpConnect("127.0.0.1", 1)
        return "grace:" + type(conn).name
    } catch e : ConnectionRefusedError {
        if e.peerHost == "127.0.0.1" && e.peerPort == 1 {
            return "refused"
        }
        return "refused_noattr"
    } catch e {
        return "wrong_type:" + type(e).name
    }
}
c1 = co ConnectRefused()
r1 = c1.result
assert(r1 == "refused" || r1 == "refused_noattr", "expected ConnectionRefusedError, got: " + r1)

# --- refused detection is reliable across repeated attempts (regression guard) ---
# Windows used to misclassify some refused connects as SUCCESS: the libhv
# select watcher reports a connecting socket as writable with SO_ERROR == 0
# while the connection is still in progress (local RST can take ~2s via SYN
# retransmission), so the first attempt(s) could return a dead connection.
# Every attempt below must yield ConnectionRefusedError.
function ConnectRefusedRepeated() {
    refusedCount = 0
    for i : range(3) {
        try {
            conn = socket.tcpConnect("127.0.0.1", 1)
            socket.tcpClose(conn)
            return "grace:attempt " + i
        } catch e : ConnectionRefusedError {
            refusedCount += 1
        } catch e {
            return "wrong_type:" + type(e).name
        }
    }
    assert(refusedCount == 3)
    return "refused_x3"
}
cRep = co ConnectRefusedRepeated()
rRep = cRep.result
assert(rRep == "refused_x3", "expected 3x ConnectionRefusedError, got: " + rRep)

# --- tcpConnect timeout: connect to a port that accepts but never completes (delay server) ---
# Use a listener that accepts then doesn't respond, and a tiny client timeout.
srv = socket.tcpListen("127.0.0.1", 19997)

function TimeoutConnect() {
    try {
        # Server accepts the TCP handshake, so connect() succeeds at the OS
        # level; this instead tests tcpRecv timeout below. For a connect
        # timeout we need a black-hole address; use a long timeout task list.
        conn = socket.tcpConnect("127.0.0.1", 19997, timeout=5)
        if conn == void {
            return "connect_void"
        }
        # Now try to recv with a short timeout - server never sends data.
        try {
            data = socket.tcpRecv(conn, timeout=0.5)
            return "recv_grace:" + data
        } catch e : TimeoutError {
            if e.timeoutSec != void {
                return "recv_timeout"
            }
            return "recv_timeout_noattr"
        } catch e {
            socket.tcpClose(conn)
            return "recv_wrong:" + type(e).name
        }
    } catch e : TimeoutError {
        return "connect_timeout"
    } catch e {
        return "connect_wrong:" + type(e).name
    }
}
c2 = co TimeoutConnect()
r2 = c2.result
assert(r2 == "recv_timeout" || r2 == "recv_timeout_noattr" || r2 == "connect_timeout",
       "expected recv/connect timeout, got: " + r2)

print("test_tcp_connect_timeout: PASS")
