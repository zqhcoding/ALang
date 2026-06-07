import net

function EchoServer() {
    s = net.tcpListen("127.0.0.1", 19997)
}

function FetchData(host, port) {
    conn = net.tcpConnect(host, port)
    net.tcpSend(conn, "ping")
    response = net.tcpRecv(conn)
    net.tcpClose(conn)
    return response
}

EchoServer()

c1 = co FetchData("127.0.0.1", 19997)
c2 = co FetchData("127.0.0.1", 19997)

otherResult = 1 + 2
<: c1.result
<: c2.result
<: otherResult
