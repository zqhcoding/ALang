# Test: net.dnsResolve (async DNS with coroutines)
import net
function DnsTest(host) {
    return net.dnsResolve(host)
}
c = co DnsTest("localhost")
<: c.result