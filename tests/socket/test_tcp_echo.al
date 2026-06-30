import socket
socket.tcpListen("127.0.0.1", 19990)

function EchoClient() {
    conn = socket.tcpConnect("127.0.0.1", 19990)
    sent = socket.tcpSend(conn, "hello from alang")
    data = socket.tcpRecv(conn)
    socket.tcpClose(conn)
    if sent != 16 { exit(1) }
    if data != "hello from alang" { exit(1) }
}
c = co EchoClient()
<: c.result
<: "PASS"
