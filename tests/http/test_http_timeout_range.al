import http

# Client timeouts are seconds carried by the transport as 16-bit whole
# seconds. A non-finite, non-positive, or over-range value cannot be honored
# (a silent wrap to 0 would disable the timeout entirely), so the adapter
# rejects it with ValueError before any request is submitted.

function ExpectTimeoutValueError(thunk, label) {
    threw = false
    exName = ""
    try {
        thunk()
    } catch e {
        threw = true
        exName = type(e).name
    }
    assert(threw, label + ": expected an exception, got none")
    assert(exName == "ValueError", label + ": expected ValueError, got " + exName)
}

big = 1e300
nan = big - big
inf = big * 2.0

# negative seconds
ExpectTimeoutValueError(function() { return http.get("http://127.0.0.1:19002/t", timeout=-1) }, "negative timeout")
ExpectTimeoutValueError(function() { return http.get("http://127.0.0.1:19002/t", connectTimeout=-0.5) }, "negative connectTimeout")
ExpectTimeoutValueError(function() { return http.post("http://127.0.0.1:19002/t", "b", timeout=-2) }, "post negative timeout")
# zero disables nothing meaningful and previously fell into transport defaults
ExpectTimeoutValueError(function() { return http.get("http://127.0.0.1:19002/t", timeout=0) }, "zero timeout")
ExpectTimeoutValueError(function() { return http.get("http://127.0.0.1:19002/t", connectTimeout=0) }, "zero connectTimeout")
# non-finite values
ExpectTimeoutValueError(function() { return http.get("http://127.0.0.1:19002/t", timeout=nan) }, "NaN timeout")
ExpectTimeoutValueError(function() { return http.get("http://127.0.0.1:19002/t", timeout=inf) }, "inf timeout")
ExpectTimeoutValueError(function() { return http.get("http://127.0.0.1:19002/t", connectTimeout=-inf) }, "-inf connectTimeout")
# over the 16-bit-second transport cap (previously wrapped to 0 = no timeout)
ExpectTimeoutValueError(function() { return http.get("http://127.0.0.1:19002/t", timeout=65536) }, "timeout over cap")
ExpectTimeoutValueError(function() { return http.get("http://127.0.0.1:19002/t", connectTimeout=65536) }, "connectTimeout over cap")
ExpectTimeoutValueError(function() { return http.request("GET", "http://127.0.0.1:19002/t", timeout=100000) }, "request timeout over cap")
# wrong types stay TypeError
sawType = false
try {
    http.get("http://127.0.0.1:19002/t", timeout="5")
} catch e {
    sawType = type(e).name == "TypeError"
}
assert(sawType, "string timeout must stay a TypeError")

# the boundary value itself is accepted (65535 s is representable); the
# request then fails on the transport (refused loopback port), proving the
# validation did not over-reject
sawConnErr = false
try {
    http.get("http://127.0.0.1:19002/t", timeout=65535)
} catch e {
    n = type(e).name
    sawConnErr = (n == "ConnectionRefusedError") || (n == "ConnectionError") || (n == "OSError") || (n == "TimeoutError")
}
assert(sawConnErr, "in-range timeout must reach the transport layer")

print("test_http_timeout_range passed")
