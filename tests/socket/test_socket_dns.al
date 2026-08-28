# Test socket.dnsResolve - SPEC 12.3.2
# dnsResolve is async (coroutine-based); must be called in `co` context.
import socket

# Resolve localhost (should return 127.0.0.1 or similar loopback)
function ResolveLocalhost() {
    return socket.dnsResolve("localhost")
}

c = co ResolveLocalhost()
result = c.result
assert(type(result).name == "str")
assert(result.len > 0)
# localhost should resolve to 127.0.0.1 (or ::1 for IPv6)
assert(result == "127.0.0.1" || result == "::1" || result.contains("127."))

# Resolve a well-known hostname (example.com is reserved for testing)
function ResolveExample() {
    return socket.dnsResolve("example.com")
}

c2 = co ResolveExample()
result2 = c2.result
assert(type(result2).name == "str")
assert(result2.len > 0)
# Should be an IPv4 address (4 octets separated by dots) or IPv6
# Just verify it's non-empty and contains digits
assert(result2.contains("0") || result2.contains("1") || result2.contains("2") || result2.contains("3") ||
       result2.contains("4") || result2.contains("5") || result2.contains("6") || result2.contains("7") ||
       result2.contains("8") || result2.contains("9"))

# Type mismatch throws TypeError (SPEC §12.3.2)
try {
    socket.dnsResolve(42)
    assert(false, "dnsResolve(42) should throw TypeError")
} catch e : TypeError {
    # expected
} catch e {
    assert(false, "should throw TypeError, got: " + type(e).name)
}

try {
    socket.dnsResolve(void)
    assert(false, "dnsResolve(void) should throw TypeError")
} catch e : TypeError {
    # expected
} catch e {
    assert(false, "should throw TypeError, got: " + type(e).name)
}

try {
    socket.dnsResolve()
    assert(false, "dnsResolve() should throw TypeError")
} catch e : TypeError {
    # expected
} catch e {
    assert(false, "should throw TypeError, got: " + type(e).name)
}

# Non-existent host throws DnsError (SPEC §12.3.2)
function ResolveNonExistent() {
    try {
        socket.dnsResolve("zzzz.invalid")
        return "should_have_thrown"
    } catch e : DnsError {
        return "dns_error"
    } catch e {
        return "wrong_type:" + type(e).name
    }
}

c3 = co ResolveNonExistent()
result3 = c3.result
assert(result3 == "dns_error", "unresolvable host should throw DnsError, got: " + result3)

print("test_socket_dns: PASS")
