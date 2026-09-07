#!al
# Test: socket client functions are dual-mode -- callable directly in the main
# coroutine (top-level), where they cooperatively block until completion.
# Covers dnsResolve / tcpConnect / tcpSend / tcpRecv / udp round trip in main.
import socket
import time

# --- dnsResolve directly in main ---
ips = socket.dnsResolve("localhost")
assert(ips != void, "main dnsResolve should resolve localhost")
<: "PASS: socket.dnsResolve in main"

# --- tcp echo: server in co, client directly in main ---
function EchoServer() {
    l = socket.tcpListen("127.0.0.1", 19120)
    while true {
        time.sleep(0.05)
    }
}
co EchoServer()
time.sleep(0.3)

c = socket.tcpConnect("127.0.0.1", 19120)
assert(c != void, "main tcpConnect should return a connection handle")
n = socket.tcpSend(c, "hello-main-tcp")
assert(n == 14, "main tcpSend should send 14 bytes, sent " + str(n))
data = socket.tcpRecv(c, 3.0)
assert(data == "hello-main-tcp", "main tcpRecv echo mismatch: '" + str(data) + "'")
socket.tcpClose(c)
<: "PASS: tcpConnect/tcpSend/tcpRecv in main"

# --- udp round trip: echo in co, client directly in main ---
function UdpEcho() {
    u = socket.udpBind("127.0.0.1", 19121)
    while true {
        try {
            pkt = socket.udpRecvFrom(u, 1.0)
            if type(pkt).name == "dict" && pkt["data"] != "" {
                socket.udpSendTo(u, pkt["data"], pkt["host"], pkt["port"])
            }
        } catch e {
            # recv timeout: re-arm
        }
    }
}
co UdpEcho()
time.sleep(0.3)
s = socket.udpBind("127.0.0.1", 0)
r = socket.udpSendTo(s, "hello-main-udp", "127.0.0.1", 19121)
assert(r == 14, "main udpSendTo should send 14 bytes, sent " + str(r))
back = socket.udpRecvFrom(s, 3.0)
assert(type(back).name == "dict", "main udpRecvFrom should return a dict")
assert(back["data"] == "hello-main-udp", "main udp echo mismatch: '" + str(back["data"]) + "'")
socket.udpClose(s)
<: "PASS: udpSendTo/udpRecvFrom in main"

<: "\nAll main-context socket client tests passed"
