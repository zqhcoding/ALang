import net
s = net.udpBind("127.0.0.1", 19995)

function client() {
    sent = net.udpSendto(s, "hello udp", "127.0.0.1", 19995)
    data = net.udpRecvfrom(s)
    net.udpClose(s)
    if sent != 9 { exit(1) }
    if data != "hello udp" { exit(1) }
}
c = co client()
<: c.result
<: "PASS"
