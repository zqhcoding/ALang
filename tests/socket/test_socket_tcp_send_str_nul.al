#!al
# socket.tcpSend must stage str payloads length-aware. The str branch reads
# the slot's strLen tail field (LangSlotStrLen), so a str with embedded NUL
# bytes sends every byte - same contract the bytes branch already had.
# Before the length-aware native string staging (reviews/issues/issue_283
# family) the str branch used strlen and silently truncated at the first
# NUL: tcpSend(conn, "a\0b") sent 1 byte instead of 3.
#
# The server echoes the received bytes back; the client asserts both the
# send count and the echoed hex.
import socket
import time

PORT = 19985

srv = socket.tcpListen("127.0.0.1", PORT, manual=true)

function Client() {
    c = socket.tcpConnect("127.0.0.1", PORT)
    sent = socket.tcpSend(c, "a\x00b\x7fc")
    r = socket.tcpRecvBytes(c, 4096, 3)
    socket.tcpClose(c)
    return [sent, r]
}

cl = co Client()
time.sleep(0.2)
conn = socket.tcpAccept(srv, 3)
got = socket.tcpRecvBytes(conn, 4096, 3)
assert(got.len == 5, %"tcpSend str should deliver 5 bytes, got: {got.len}")
assert(got.hex() == "6100627f63", "tcpSend str byte fidelity mismatch: " + got.hex())
socket.tcpSend(conn, got)
r = cl.result
assert(r[0] == 5, %"tcpSend str should report 5 sent, sent: {r[0]}")
assert(r[1].hex() == "6100627f63", "client-side echo fidelity mismatch: " + r[1].hex())
socket.tcpClose(conn)

socket.tcpClose(srv)
print("test_socket_tcp_send_str_nul: all assertions passed")
