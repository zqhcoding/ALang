import socket
s = socket.tcpListen("127.0.0.1", 19998)
function Client() {
    conn = socket.tcpConnect("127.0.0.1", 19998)
    sent = socket.tcpSend(conn, "test")
    data = socket.tcpRecv(conn)
    socket.tcpClose(conn)
    data2 = socket.tcpRecv(conn)
    <: "PASS"
}
c = co Client()
<: c.result
