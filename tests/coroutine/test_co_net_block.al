import net

function echo_server() {
    s = net.tcp_listen("127.0.0.1", 19997)
}

function fetch_data(host, port) {
    conn = net.tcp_connect(host, port)
    net.tcp_send(conn, "ping")
    response = net.tcp_recv(conn)
    net.tcp_close(conn)
    return response
}

echo_server()

c1 = co fetch_data("127.0.0.1", 19997)
c2 = co fetch_data("127.0.0.1", 19997)

other_result = 1 + 2
<: c1.result
<: c2.result
<: other_result
