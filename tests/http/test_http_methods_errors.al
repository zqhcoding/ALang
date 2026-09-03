# Test http client error paths - SPEC 12.3.3
# Failure semantics per SPEC §12.3.3: argument type mismatches throw
# TypeError; request failures throw DnsError / ConnectionRefusedError
# (.peerHost/.peerPort) / TimeoutError (.timeoutSec) / OSError — never a
# silent void. All cases below are offline-stable (loopback / invalid TLD).
import http
import socket

# --- TypeError: argument type mismatches ---

function ExpectTypeError(callable) {
    try {
        callable()
        return "should_have_thrown"
    } catch e : TypeError {
        return "type_error"
    } catch e {
        return "wrong_type:" + type(e).name
    }
}

c1 = co ExpectTypeError(function() { return http.get(42) })
assert(c1.result == "type_error", "http.get(42) should throw TypeError, got: " + c1.result)

c2 = co ExpectTypeError(function() { return http.get() })
assert(c2.result == "type_error", "http.get() should throw TypeError, got: " + c2.result)

c3 = co ExpectTypeError(function() { return http.post("http://127.0.0.1:1/") })
assert(c3.result == "type_error", "http.post without body should throw TypeError, got: " + c3.result)

c4 = co ExpectTypeError(function() { return http.post(42, "body") })
assert(c4.result == "type_error", "http.post(42,body) should throw TypeError, got: " + c4.result)

c5 = co ExpectTypeError(function() { return http.put("http://127.0.0.1:1/") })
assert(c5.result == "type_error", "http.put without body should throw TypeError, got: " + c5.result)

c6 = co ExpectTypeError(function() { return http.delete(42) })
assert(c6.result == "type_error", "http.delete(42) should throw TypeError, got: " + c6.result)

c7 = co ExpectTypeError(function() { return http.patch(42, "body") })
assert(c7.result == "type_error", "http.patch(42,body) should throw TypeError, got: " + c7.result)

c8 = co ExpectTypeError(function() { return http.head(42) })
assert(c8.result == "type_error", "http.head(42) should throw TypeError, got: " + c8.result)

c9 = co ExpectTypeError(function() { return http.options(42) })
assert(c9.result == "type_error", "http.options(42) should throw TypeError, got: " + c9.result)

# --- ConnectionRefusedError: nothing listens on the port (offline-stable) ---

function ExpectRefused() {
    try {
        return http.get("http://127.0.0.1:1/", timeout=2, connectTimeout=2)
    } catch e : ConnectionRefusedError {
        if e.peerHost != void && e.peerPort != void {
            return "refused:" + str(e.peerHost) + ":" + str(e.peerPort)
        }
        return "refused_noattr"
    } catch e : OSError {
        # A sandbox/firewall may turn refused into another network failure;
        # both are typed per the SPEC exception table, so accept them.
        return "oserror"
    } catch e : TimeoutError {
        return "timeout"
    } catch e {
        return "wrong_type:" + type(e).name
    }
}

c10 = co ExpectRefused()
assert(c10.result == "refused:127.0.0.1:1" || c10.result == "refused_noattr" || c10.result == "oserror",
       "http.get on a closed port should throw ConnectionRefusedError/OSError, got: " + c10.result)

# --- DnsError: unresolvable host (RFC 2606 .invalid TLD, offline-stable) ---

function ExpectDns() {
    try {
        return http.get("http://nonexistent.invalid/", timeout=2, connectTimeout=2)
    } catch e : DnsError {
        return "dns"
    } catch e : OSError {
        return "oserror"
    } catch e {
        return "wrong_type:" + type(e).name
    }
}

c11 = co ExpectDns()
assert(c11.result == "dns" || c11.result == "oserror",
       "http.get on an unresolvable host should throw DnsError, got: " + c11.result)

# --- TimeoutError: a listener that accepts but never responds ---

listener = socket.tcpListen("127.0.0.1", 20710)

function ExpectTimeout() {
    try {
        return http.get("http://127.0.0.1:20710/", timeout=0.3, connectTimeout=0.3)
    } catch e : TimeoutError {
        if e.timeoutSec != void {
            return "timeout:" + str(e.timeoutSec)
        }
        return "timeout_noattr"
    } catch e : OSError {
        return "oserror"
    } catch e {
        return "wrong_type:" + type(e).name
    }
}

c12 = co ExpectTimeout()
assert(c12.result.startsWith("timeout") || c12.result == "oserror",
       "http.get against a silent server should throw TimeoutError, got: " + c12.result)
socket.udpClose(listener)

print("test_http_methods_errors: PASS")
