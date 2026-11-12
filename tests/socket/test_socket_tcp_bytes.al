# Test socket byte-faithful TCP I/O - SPEC 12.3.2
# Covers: tcpSend(bytes) length-aware sends with NUL bytes, tcpRecvBytes
# byte fidelity, partial reads (maxBytes), default cap, and hex round-trips.
import socket
import time

PORT = 19980

srv = socket.tcpListen("127.0.0.1", PORT, manual=true)

# --- bytes round trip with NUL and high bytes through tcpSend(bytes) ---

function Client() {
    c = socket.tcpConnect("127.0.0.1", PORT)
    payload = b"\x00\x01\xff\x00binary\x00tail"
    sent = socket.tcpSend(c, payload)
    r = socket.tcpRecvBytes(c, 4096, 3)
    socket.tcpClose(c)
    return [sent, r]
}

cl = co Client()
time.sleep(0.2)
conn = socket.tcpAccept(srv, 3)
got = socket.tcpRecvBytes(conn, 4096, 3)
assert(got.len == 15, %"byte-faithful length mismatch: {got.len}")
assert(got.hex() == "0001ff0062696e617279007461696c", "byte fidelity mismatch: " + got.hex())
socket.tcpSend(conn, b"\xde\xad\xbe\xef\x00")
r = cl.result
assert(r[0] == 15, %"tcpSend(bytes) should send all 15 bytes, sent: {r[0]}")
assert(r[1].hex() == "deadbeef00", "client-side byte fidelity mismatch: " + r[1].hex())
socket.tcpClose(conn)

# --- partial read: a large send is consumed in maxBytes chunks ---

BIG = ""
for i : range(200) {
    BIG += "0123456789"
}
# BIG is 2000 bytes; use repeated sends to make 8000 bytes total
function BigClient() {
    c = socket.tcpConnect("127.0.0.1", PORT)
    total = 0
    for i : range(4) {
        total += socket.tcpSend(c, BIG)
    }
    socket.tcpRecvBytes(c, 4096, 3)
    socket.tcpClose(c)
    return total
}

cl2 = co BigClient()
time.sleep(0.3)
conn2 = socket.tcpAccept(srv, 3)
received = 0
while received < 8000 {
    chunk = socket.tcpRecvBytes(conn2, 4096, 3)
    if chunk.len == 0 {
        break
    }
    received += chunk.len
}
assert(received == 8000, %"chunked read should total 8000, got: {received}")
assert(received % 4096 == 8000 % 4096 || received == 8000, "unexpected chunking")
socket.tcpSend(conn2, "done")
assert(cl2.result == 8000, %"big client send total mismatch: {cl2.result}")
socket.tcpClose(conn2)

# --- default maxBytes caps a single read at 4096 ---

function DefClient() {
    c = socket.tcpConnect("127.0.0.1", PORT)
    socket.tcpSend(c, BIG)   # 2000 bytes
    socket.tcpRecvBytes(c, 4096, 3)
    socket.tcpClose(c)
    return "ok"
}

cl3 = co DefClient()
time.sleep(0.3)
conn3 = socket.tcpAccept(srv, 3)
first = socket.tcpRecvBytes(conn3)
rest = 0
if first.len < 2000 {
    rest = 2000 - first.len
    chunk = socket.tcpRecvBytes(conn3)
    rest -= chunk.len
}
assert(first.len <= 4096, %"default read should not exceed 4096: {first.len}")
assert(rest == 0, %"all 2000 bytes should arrive across two reads, missing: {rest}")
socket.tcpSend(conn3, "ok")
assert(cl3.result == "ok", "default-cap client mismatch: " + cl3.result)
socket.tcpClose(conn3)

# --- EOF: peer close yields empty bytes ---

function EofClient() {
    c = socket.tcpConnect("127.0.0.1", PORT)
    socket.tcpClose(c)
    return "closed"
}

cl4 = co EofClient()
time.sleep(0.3)
conn4 = socket.tcpAccept(srv, 3)
tail = socket.tcpRecvBytes(conn4, 4096, 3)
assert(tail.len == 0, %"EOF should yield empty bytes, got: {tail.len}")
socket.tcpClose(conn4)

# --- tcpSend(bytes) on a closed connection throws BrokenPipeError ---

dead = socket.tcpConnect("127.0.0.1", PORT)
socket.tcpClose(dead)
try {
    socket.tcpSend(dead, b"\x00\x01")
    assert(false, "send on closed connection should have thrown")
} catch e : BrokenPipeError {
    # expected
} catch e {
    assert(false, %"send bytes on closed conn threw wrong type: {type(e).name}")
}

socket.udpClose(srv)
print("test_socket_tcp_bytes: PASS")
