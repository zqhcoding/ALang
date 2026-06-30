import socket
s = socket.tcpListen("127.0.0.1", 19993)
<: "listen done"
function client() {
    conn = socket.tcpConnect("127.0.0.1", 19993)
    <: "connected"
    socket.tcpClose(conn)
    <: "closed"
}
c = co client()
<: c.result
