import http
import time

# Streaming http.post over HTTPS (TLS). Best-effort test: requires network
# access. The chunk callback must receive the body of a real HTTPS endpoint.
#
# Note: example.com replies 405 (with a different body length) to POST and 200
# to GET, so no cross-check against a non-streaming GET is performed — the
# streaming path is verified on its own (TLS handshake, chunk delivery, and
# full-body reassembly).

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
coFetch = co Fetch()
result = coFetch.result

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