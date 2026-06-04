# Test: TCP connect + send + recv
import net

function echo_client() {
    <: "connecting..."
    conn = net.tcp_connect("127.0.0.1", 9999)
    <: type(conn).name
    net.tcp_send(conn, "hello from alang")
    <: "sent"
    data = net.tcp_recv(conn)
    <: data
    net.tcp_close(conn)
    <: "closed"
}

co echo_client()