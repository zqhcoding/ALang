import socket
s = socket.tcpListen("127.0.0.1", 19998)
function Client() {
    conn = socket.tcpConnect("127.0.0.1", 19998)
    if conn == void { return "connect failed" }
    sent = socket.tcpSend(conn, "test")
    data = socket.tcpRecv(conn)
    socket.tcpClose(conn)
    # After close, recv must not crash. It may return void/"" gracefully or
    # throw an error (the connection object is no longer valid).
    try {
        data2 = socket.tcpRecv(conn)
        return "recv_grace"
    } catch e {
        return "recv_throws"
    }
}
c = co Client()
<: c.result
<: "PASS"
