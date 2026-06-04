import net
function echo_client() {
    conn = net.tcp_connect("127.0.0.1", 9990)
    <: "connected"
    sent = net.tcp_send(conn, "hello from alang")
    <: "sent:"
    <: sent
    data = net.tcp_recv(conn)
    <: "echo:"
    <: data
    net.tcp_close(conn)
    <: "closed"
}
c = co echo_client()
<: c.result
