import http
import time

# A connect-phase timeout is a TimeoutError carrying .timeoutSec, not a
# generic OSError: the exception table promises TimeoutError for request
# timeouts, and the connect phase is the first part of the request. The
# probe dials a documentation-range address (192.0.2.0/24, RFC 5737) whose
# packets are not routable, so the connect phase hangs until the budget
# expires.

function ExpectTimeout(thunk, label) {
    threw = false
    exName = ""
    secs = -1.0
    start = time.monotonic()
    try {
        thunk()
    } catch e {
        threw = true
        exName = type(e).name
        if exName == "TimeoutError" {
            secs = e.timeoutSec
        }
    }
    elapsed = time.monotonic() - start
    assert(threw, label + ": expected an exception, got none")
    assert(exName == "TimeoutError", %"expected TimeoutError, got {exName} after {elapsed}s ({label})")
    assert(secs > 0.0, %"TimeoutError must carry .timeoutSec, got: {secs} ({label})")
    return elapsed
}


# short connect budget honored on the unroutable address (the old transport
# behavior surfaced this as OSError and kept the phase running for up to its
# 10 s internal default)
e1 = ExpectTimeout(function() { return http.get("http://192.0.2.1:81/slow", timeout=6, connectTimeout=1) },
                  "connectTimeout=1")
assert(e1 < 5.0, %"a 1 s connect budget must not stretch toward the 10 s default, took {e1}s")

e2 = ExpectTimeout(function() { return http.get("http://192.0.2.1:81/slow", timeout=2, connectTimeout=6) },
                   "overall timeout bounds the connect phase")
assert(e2 < 4.0, %"the overall timeout must bound the connect phase, took {e2}s")

# a resolvable-but-refused address keeps its ConnectionRefusedError class
sawRefused = false
try {
    http.get("http://127.0.0.1:19005/refused-probe", timeout=2, connectTimeout=2)
} catch e {
    sawRefused = type(e).name == "ConnectionRefusedError"
}
assert(sawRefused, "refused connect must stay ConnectionRefusedError")

# an unresolvable name stays DnsError
sawDns = false
try {
    http.get("http://nonexistent.invalid/", timeout=2, connectTimeout=2)
} catch e {
    sawDns = type(e).name == "DnsError"
}
assert(sawDns, "unresolvable host must stay DnsError")

print("test_http_connect_timeout_class passed")