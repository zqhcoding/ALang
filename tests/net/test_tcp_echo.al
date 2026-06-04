import net
net.tcp_listen("127.0.0.1", 19990)

function echo_client() {
    conn = net.tcp_connect("127.0.0.1", 19990)
    sent = net.tcp_send(conn, "hello from alang")
    data = net.tcp_recv(conn)
    net.tcp_close(conn)
    if sent != 16 { exit(1) }
    if data != "hello from alang" { exit(1) }
}
c = co echo_client()
<: c.result
<: "PASS"
