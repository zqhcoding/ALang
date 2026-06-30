import socket

function EchoServer() {
    s = socket.tcpListen("127.0.0.1", 19997)
}

function FetchData(host, port) {
    conn = socket.tcpConnect(host, port)
    socket.tcpSend(conn, "ping")
    response = socket.tcpRecv(conn)
    socket.tcpClose(conn)
    return response
}

EchoServer()

c1 = co FetchData("127.0.0.1", 19997)
c2 = co FetchData("127.0.0.1", 19997)

otherResult = 1 + 2
<: c1.result
<: c2.result
<: otherResult
