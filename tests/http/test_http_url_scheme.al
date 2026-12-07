import http

# The client functions take an absolute URL by contract: the scheme names the
# transport and the host names the peer. Relative paths, empty strings, bare
# host names, and bare schemes have no peer - a transport-layer default host
# fallback would silently send the request somewhere the caller did not name.
# All of them fail fast with ValueError before any connection is made.

function ExpectSchemeValueError(thunk, label) {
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

# relative path with scheme-less spelling
ExpectSchemeValueError(function() { return http.get("/api/status") }, "relative path")
# empty URL
ExpectSchemeValueError(function() { return http.get("") }, "empty url")
# bare host name, no scheme
ExpectSchemeValueError(function() { return http.get("example.com/status") }, "bare host")
# bare scheme only
ExpectSchemeValueError(function() { return http.get("http://") }, "bare scheme")
# scheme with path but no host
ExpectSchemeValueError(function() { return http.get("http:///only-path") }, "scheme and path, no host")
# unsupported scheme
ExpectSchemeValueError(function() { return http.get("ftp://example.com/file") }, "ftp scheme")

# the same contract covers the body verbs and the fixed-verb helpers
ExpectSchemeValueError(function() { return http.post("/x", "body") }, "post relative path")
ExpectSchemeValueError(function() { return http.post("", "body") }, "post empty url")
ExpectSchemeValueError(function() { return http.put("example.com/up", "body") }, "put bare host")
ExpectSchemeValueError(function() { return http.delete("ftp://example.com/f") }, "delete ftp scheme")
ExpectSchemeValueError(function() { return http.patch("/p", "b") }, "patch relative path")
ExpectSchemeValueError(function() { return http.head("/h") }, "head relative path")
ExpectSchemeValueError(function() { return http.options("localhost/o") }, "options bare host")
ExpectSchemeValueError(function() { return http.request("GET", "/r") }, "request relative path")
ExpectSchemeValueError(function() { return http.request("MKCOL", "http://") }, "request bare scheme")

# a well-formed URL passes validation and reaches the transport layer; the
# refused connection (closed port on loopback) surfaces as a connection-class
# error, never as the scheme ValueError
sawConnErr = false
try {
    http.get("http://127.0.0.1:19001/scheme-ok-probe", timeout=1, connectTimeout=1)
} catch e {
    n = type(e).name
    sawConnErr = (n == "ConnectionRefusedError") || (n == "ConnectionError") || (n == "OSError") || (n == "TimeoutError")
}
assert(sawConnErr, "well-formed URL must reach the transport layer, not the scheme validation")

print("test_http_url_scheme passed")
