import net
s = net.tcp_listen("127.0.0.1", 19993)
<: "listen done"
function client() {
    conn = net.tcp_connect("127.0.0.1", 19993)
    <: "connected"
    net.tcp_close(conn)
    <: "closed"
}
c = co client()
<: c.result
