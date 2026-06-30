# Test: socket.dnsResolve (async DNS with coroutines)
import socket
function DnsTest(host) {
    return socket.dnsResolve(host)
}
c = co DnsTest("localhost")
<: c.result