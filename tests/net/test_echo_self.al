import net
s = net.tcp_listen("127.0.0.1", 19994)
function client() {
    conn = net.tcp_connect("127.0.0.1", 19994)
    sent = net.tcp_send(conn, "hello")
    data = net.tcp_recv(conn)
    net.tcp_close(conn)
    if data != "hello" { exit(1) }
}
c = co client()
<: c.result
<: "PASS"
