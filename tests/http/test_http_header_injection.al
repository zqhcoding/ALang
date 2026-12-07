import http

# Request headers go onto the wire verbatim between the request line and the
# body. A CR or LF inside a name or value lets the caller forge extra header
# lines or terminate the header section early (request smuggling). Both parts
# are validated; a violation is ValueError raised before any connection is
# made, so no server is needed for these arms.

function ExpectHeaderValueError(thunk, label) {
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

# CRLF inside the header NAME injects a whole forged line
ExpectHeaderValueError(function() {
    return http.post("http://127.0.0.1:19003/p", "b", headers={"X\r\nInjected: 1": "v"})
}, "CRLF in header name")
# bare CR and bare LF are equally line-breaking
ExpectHeaderValueError(function() {
    return http.post("http://127.0.0.1:19003/p", "b", headers={"X\rBad": "v"})
}, "CR in header name")
ExpectHeaderValueError(function() {
    return http.post("http://127.0.0.1:19003/p", "b", headers={"X\nBad": "v"})
}, "LF in header name")
# CRLF inside the VALUE injects in the same way
ExpectHeaderValueError(function() {
    return http.post("http://127.0.0.1:19003/p", "b", headers={"X-Ok": "v\r\nInjected: 1"})
}, "CRLF in header value")
ExpectHeaderValueError(function() {
    return http.post("http://127.0.0.1:19003/p", "b", headers={"X-Ok": "v\nInjected: 1"})
}, "LF in header value")

# the fixed-verb helpers validate the same way
ExpectHeaderValueError(function() {
    return http.put("http://127.0.0.1:19003/p", "b", headers={"X\nBad": "v"})
}, "put LF header")
ExpectHeaderValueError(function() {
    return http.delete("http://127.0.0.1:19003/p", headers={"X\r\nBad": "v"})
}, "delete CRLF header")
ExpectHeaderValueError(function() {
    return http.patch("http://127.0.0.1:19003/p", "b", headers={"X\nBad": "v"})
}, "patch LF header")
ExpectHeaderValueError(function() {
    return http.head("http://127.0.0.1:19003/p", headers={"X\nBad": "v"})
}, "head LF header")
ExpectHeaderValueError(function() {
    return http.options("http://127.0.0.1:19003/p", headers={"X\nBad": "v"})
}, "options LF header")
ExpectHeaderValueError(function() {
    return http.request("PROPFIND", "http://127.0.0.1:19003/p", headers={"X\nBad": "v"})
}, "request LF header")

# clean headers of the same shape pass validation and reach the transport
# (refused loopback port), proving the check is surgical
sawConnErr = false
try {
    http.post("http://127.0.0.1:19003/p", "b", headers={"X-Ok": "fine", "X-Multi Word-Dashes_1.2": "also fine"},
              timeout=2, connectTimeout=2)
} catch e {
    n = type(e).name
    sawConnErr = (n == "ConnectionRefusedError") || (n == "ConnectionError") || (n == "OSError") || (n == "TimeoutError")
}
assert(sawConnErr, "clean headers must reach the transport layer")

print("test_http_header_injection passed")
