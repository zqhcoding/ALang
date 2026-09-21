import http
import time

# Streaming http.post over HTTPS (TLS). Best-effort test: requires network
# access. The chunk callback must receive the body of a real HTTPS endpoint.
#
# Note: example.com replies 405 (with a different body length) to POST and 200
# to GET, so no cross-check against a non-streaming GET is performed — the
# streaming path is verified on its own (TLS handshake, chunk delivery, and
# full-body reassembly).
#
# Transport failures (DNS / TLS / connect / reset before any response head)
# surface as the typed exceptions SPEC 12.3.3 promises; they are environmental
# on an external endpoint, so the test self-skips on them instead of failing
# the suite probabilistically.

received = []
function Cb(chunk) {
    received.push(chunk)
    return true
}

# Verify TLS streaming against a well-known public endpoint.
url = "https://www.example.com/"
function Fetch() {
    return http.post(url, "", {}, Cb)
}

result = void
try {
    coFetch = co Fetch()
    result = coFetch.result
} catch e : DnsError {
    <: "SKIP (network unavailable: DnsError): test_http_post_streaming_https"
    exit(0)
} catch e : TimeoutError {
    <: "SKIP (network unavailable: TimeoutError): test_http_post_streaming_https"
    exit(0)
} catch e : ConnectionRefusedError {
    <: "SKIP (network unavailable: ConnectionRefusedError): test_http_post_streaming_https"
    exit(0)
} catch e : OSError {
    <: "SKIP (network unavailable: OSError): test_http_post_streaming_https"
    exit(0)
}

<: "HTTPS streaming result len=" + str(result.body.len) + " chunks=" + str(received.len)

assert(type(result).name == "object", "HTTPS streaming returned a Response, got " + type(result).name)
assert(result.body.len > 100, "HTTPS body length > 100, got " + str(result.body.len))
assert(result.body.contains("<html") || result.body.contains("Example Domain"), "HTTPS body looks like example.com")
assert(received.len >= 1, "HTTPS streaming delivered at least one chunk")

# Full body must equal the concatenation of all delivered chunks.
full = ""
for c : received {
    full = full + c
}
assert(full == result.body, "reassembled chunks equal the returned body")

<: "PASS"
