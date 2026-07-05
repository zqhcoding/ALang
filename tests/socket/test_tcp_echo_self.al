import socket
s = socket.tcpListen("127.0.0.1", 19994)
function Client() {
    conn = socket.tcpConnect("127.0.0.1", 19994)
    sent = socket.tcpSend(conn, "hello")
    data = socket.tcpRecv(conn)
    socket.tcpClose(conn)
    if data != "hello" { exit(1) }
}
c = co Client()
<: c.result
<: "PASS"
