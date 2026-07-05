import socket
s = socket.udpBind("127.0.0.1", 19995)

function Client() {
    sent = socket.udpSendto(s, "hello udp", "127.0.0.1", 19995)
    data = socket.udpRecvfrom(s)
    socket.udpClose(s)
    if sent != 9 { exit(1) }
    if data != "hello udp" { exit(1) }
}
c = co Client()
<: c.result
<: "PASS"
