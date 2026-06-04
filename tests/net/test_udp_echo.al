import net
s = net.udp_bind("127.0.0.1", 19995)

function client() {
    sent = net.udp_sendto(s, "hello udp", "127.0.0.1", 19995)
    data = net.udp_recvfrom(s)
    net.udp_close(s)
    if sent != 9 { exit(1) }
    if data != "hello udp" { exit(1) }
}
c = co client()
<: c.result
<: "PASS"
