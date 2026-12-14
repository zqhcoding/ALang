import socket
import time

function ChurnClient(port, payload) {
    c = socket.tcpConnect("127.0.0.1", port, 2.0)
    socket.tcpSend(c, payload)
    socket.tcpClose(c)
}

function LiveClient(port, payload) {
    c = socket.tcpConnect("127.0.0.1", port, 2.0)
    socket.tcpSend(c, payload)
    reply = socket.tcpRecv(c, 2.0)
    socket.tcpClose(c)
    return reply
}

# Exercise listeners that receive short connections before their pending
# queues are discarded. The following listener must still deliver data after
# those listeners have been closed.
churnClients = []
for attempt : range(3) {
    port = 19960 + attempt
    churn = socket.tcpListen("127.0.0.1", port, manual=true)
    churnClients = []
    for i : range(4) {
        churnClients.append(co ChurnClient(port, "churn" + str(i)))
    }
    time.sleep(0.05)
    for client : churnClients {
        client.wait(2000)
    }
    socket.udpClose(churn)
}

livePort = 19970
listener = socket.tcpListen("127.0.0.1", livePort, manual=true)
liveClients = []
for i : range(4) {
    liveClients.append(co LiveClient(livePort, "live" + str(i)))
}

for i : range(4) {
    conn = socket.tcpAccept(listener, 2.0)
    got = socket.tcpRecv(conn, 2.0)
    assert(got.len >= 5 && got[0:4] == "live", "manual listener delivered the wrong payload")
    socket.tcpSend(conn, got)
    socket.tcpClose(conn)
}
for client : liveClients {
    client.wait(2000)
}
socket.udpClose(listener)
print("test_socket_manual_listener_churn: PASS")
