import http
import time

# TLS keyword arguments are strictly typed. verify is bool and caBundle is a
# string path; a present value of the wrong type is TypeError. Silently
# treating verify=1 or a non-string caBundle as its default would flip the
# security posture the caller asked for. The server side follows the same
# rule: a non-string cert must not silently start a PLAINTEXT listener where
# the caller asked for TLS.

function ExpectTypeError(thunk, label) {
    threw = false
    exName = ""
    try {
        thunk()
    } catch e {
        threw = true
        exName = type(e).name
    }
    assert(threw, label + ": expected an exception, got none")
    assert(exName == "TypeError", label + ": expected TypeError, got " + exName)
}

# client side: verify / caBundle on the verbs that carry them
ExpectTypeError(function() { return http.get("http://127.0.0.1:19004/t", verify=1) }, "get verify int")
ExpectTypeError(function() { return http.get("http://127.0.0.1:19004/t", verify="true") }, "get verify string")
ExpectTypeError(function() { return http.get("http://127.0.0.1:19004/t", caBundle=42) }, "get caBundle int")
ExpectTypeError(function() { return http.get("http://127.0.0.1:19004/t", caBundle=["/tmp/ca.pem"]) }, "get caBundle list")
ExpectTypeError(function() { return http.post("http://127.0.0.1:19004/t", "b", verify=1) }, "post verify int")
ExpectTypeError(function() { return http.post("http://127.0.0.1:19004/t", "b", caBundle=42) }, "post caBundle int")
ExpectTypeError(function() { return http.request("GET", "http://127.0.0.1:19004/t", verify=1) }, "request verify int")
ExpectTypeError(function() { return http.request("GET", "http://127.0.0.1:19004/t", caBundle=42) }, "request caBundle int")

# absent (void) and correctly-typed values keep the defaults / proceed
sawConnErr = false
try {
    http.get("http://127.0.0.1:19004/t", timeout=1, connectTimeout=1, verify=true, caBundle=void)
} catch e {
    n = type(e).name
    sawConnErr = (n == "ConnectionRefusedError") || (n == "ConnectionError") || (n == "OSError") || (n == "TimeoutError")
}
assert(sawConnErr, "typed verify/caBundle must reach the transport layer")

# server side: cert must be a string when provided; a non-string cert must
# throw instead of silently starting a plaintext listener
ExpectTypeError(function() { http.server("127.0.0.1", 19157, function(req) { return "x" }, cert=1) }, "server cert int")
ExpectTypeError(function() { http.server("127.0.0.1", 19157, function(req) { return "x" }, cert=b"pem") }, "server cert bytes")
ExpectTypeError(function() { http.server("127.0.0.1", 19157, function(req) { return "x" }, cert="/tmp/ca.pem", key=42) }, "server key int")

# a string cert without its key still fails the pairing check
sawPair = false
try {
    http.server("127.0.0.1", 19157, function(req) { return "x" }, cert="/tmp/nonexistent.pem")
} catch e {
    sawPair = type(e).name == "TypeError"
}
assert(sawPair, "cert without key must fail the pairing check")

# control: a plaintext server with no TLS arguments binds and answers
srv = http.server("127.0.0.1", 19157, function(req) { return "kw-ok" })
co { srv.serve() }
time.sleep(0.3)
resp = http.get("http://127.0.0.1:19157/kw", timeout=3, connectTimeout=3)
assert(resp.body == "kw-ok", "plaintext control server must answer, got: " + resp.body)
srv.stop()

print("test_http_kw_types passed")
