import net
s = net.tcpListen("127.0.0.1", 19994)
function client() {
    conn = net.tcpConnect("127.0.0.1", 19994)
    sent = net.tcpSend(conn, "hello")
    data = net.tcpRecv(conn)
    net.tcpClose(conn)
    if data != "hello" { exit(1) }
}
c = co client()
<: c.result
<: "PASS"
