import socket
s = socket.udpBind("127.0.0.1", 19995)

function Client() {
    sent = socket.udpSendTo(s, "hello udp", "127.0.0.1", 19995)
    # SPEC §12.3.2: udpRecvFrom returns dict {data, host, port}
    pkt = socket.udpRecvFrom(s)
    socket.udpClose(s)
    if sent != 9 { exit(1) }
    if type(pkt).name != "dict" { exit(1) }
    if pkt["data"] != "hello udp" { exit(1) }
    if pkt["host"] != "127.0.0.1" { exit(1) }
    if pkt["port"] != 19995 { exit(1) }
}
c = co Client()
<: c.result
<: "PASS"
