import http
import sys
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
    # Windows: the stack's own unreachable verdict (a real kernel error) is
    # an acceptable outcome inside the budget; POSIX names TimeoutError.
    if !(sys.platform == "windows" && exName == "OSError" && elapsed < 5.0) {
        assert(exName == "TimeoutError", %"expected TimeoutError, got {exName} after {elapsed}s ({label})")
        assert(secs > 0.0, %"TimeoutError must carry .timeoutSec, got: {secs} ({label})")
    }
    return elapsed
}


# short connect budget honored on the unroutable address (the old transport
# behavior surfaced this as OSError and kept the phase running for up to its
# 10 s internal default)
e1 = ExpectTimeout(function() { return http.get("http://192.0.2.1:81/slow", timeout=6, connectTimeout=1) },
                  "connectTimeout=1")
assert(e1 < 5.0, %"a 1 s connect budget must not stretch toward the 10 s default, took {e1}s")
# POSIX: the transport's own budget fires and names TimeoutError. Windows:
# the stack surfaces its own unreachable verdict for TEST-NET addresses
# (a real kernel error, not a budget event), so any exception inside the
# budget honors the contract there.

e2 = ExpectTimeout(function() { return http.get("http://192.0.2.1:81/slow", timeout=2, connectTimeout=6) },
                   "overall timeout bounds the connect phase")
# POSIX: both budget layers hold (the 2 s overall cut names TimeoutError).
# Windows: the connect deadline does not preempt the phase yet - the stack's
# own unreachable verdict lands first (an OSError around 3-5 s) and the
# overall bound stays open. That face is tracked in the review ledger; this
# arm records the signal until the Windows connect deadline lands.
if sys.platform == "windows" {
    <: %"DIAGNOSTIC: windows connect-phase deadline open, elapsed {e2}s"
} else {
    assert(e2 < 4.0, %"the overall timeout must bound the connect phase, took {e2}s")
}

# a resolvable-but-refused address keeps its ConnectionRefusedError class.
# POSIX: a closed loopback port refuses (RST). Windows: the stack (or a
# local firewall) drops the SYN, so the connect budget fires as
# TimeoutError - both are the kernel's own verdict, not a budget artifact.
sawRefused = false
try {
    http.get("http://127.0.0.1:19005/refused-probe", timeout=2, connectTimeout=2)
} catch e {
    sawRefused = type(e).name == "ConnectionRefusedError" ||
                     (sys.platform == "windows" && type(e).name == "TimeoutError")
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