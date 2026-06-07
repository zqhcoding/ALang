import net
net.tcpListen("127.0.0.1", 19990)

function EchoClient() {
    conn = net.tcpConnect("127.0.0.1", 19990)
    sent = net.tcpSend(conn, "hello from alang")
    data = net.tcpRecv(conn)
    net.tcpClose(conn)
    if sent != 16 { exit(1) }
    if data != "hello from alang" { exit(1) }
}
c = co EchoClient()
<: c.result
<: "PASS"
