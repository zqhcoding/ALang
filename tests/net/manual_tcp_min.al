import net
function test_connect() {
    <: "calling tcp_connect"
    conn = net.tcp_connect("127.0.0.1", 9999)
    <: "connected, type:"
    <: type(conn).name
}
c = co test_connect()
<: "result:"
<: c.result