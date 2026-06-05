# Test: net.dns_resolve (async DNS with coroutines)
import net
function dns_test(host) {
    return net.dns_resolve(host)
}
c = co dns_test("localhost")
<: c.result