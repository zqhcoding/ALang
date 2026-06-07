import net
s = net.tcpListen("127.0.0.1", 19993)
<: "listen done"
function client() {
    conn = net.tcpConnect("127.0.0.1", 19993)
    <: "connected"
    net.tcpClose(conn)
    <: "closed"
}
c = co client()
<: c.result
