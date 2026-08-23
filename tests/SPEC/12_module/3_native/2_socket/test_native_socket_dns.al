#!al
# SPEC §12.3.2 socket.dnsResolve validation
import socket

# dnsResolve is async (must run in coroutine)
function ResolveLocalhost() {
    return socket.dnsResolve("localhost")
}

c = co ResolveLocalhost()
result = c.result
assert(type(result).name == "str")
assert(result.len > 0)
# localhost should resolve to 127.0.0.1 (IPv4 loopback) or ::1 (IPv6)
assert(result == "127.0.0.1" || result == "::1" || result.contains("127."))

# Type mismatch returns void (sync, not in coroutine)
assert(socket.dnsResolve(42) == void)
assert(socket.dnsResolve(void) == void)
assert(socket.dnsResolve() == void)

# Non-resolvable host returns empty string or void (impl-defined)
function ResolveNonExistent() {
    return socket.dnsResolve("this-host-does-not-exist-123456789.invalid")
}

c2 = co ResolveNonExistent()
r2 = c2.result
assert(r2 == "" || r2 == void)
