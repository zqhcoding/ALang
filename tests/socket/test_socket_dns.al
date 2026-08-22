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

# Type mismatch returns void (sync, not in coroutine)
r1 = socket.dnsResolve(42)
assert(r1 == void)

r2 = socket.dnsResolve(void)
assert(r2 == void)

r3 = socket.dnsResolve()
assert(r3 == void)

# Non-existent host returns empty string (impl-defined) or void
function ResolveNonExistent() {
    return socket.dnsResolve("this-host-does-not-exist-123456789.invalid")
}

c3 = co ResolveNonExistent()
result3 = c3.result
# Impl-defined: may return empty string or void for unresolvable hosts
assert(result3 == "" || result3 == void)

print("test_socket_dns: PASS")
