import http

# The bind port follows the same 16-bit contract as the socket module:
# a value outside [0, 65535] wraps at the htons boundary and would silently
# bind a port the caller did not name. It is a TypeError before any bind.

function ExpectPortTypeError(thunk, label) {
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

ExpectPortTypeError(function() { http.server("127.0.0.1", 70000, function(req) { return "x" }) }, "port wraps 70000")
ExpectPortTypeError(function() { http.server("127.0.0.1", -1, function(req) { return "x" }) }, "negative port")
ExpectPortTypeError(function() { http.server("127.0.0.1", 65536, function(req) { return "x" }) }, "port over max")
ExpectPortTypeError(function() { http.server("127.0.0.1", 1000000, function(req) { return "x" }) }, "port far over max")

print("test_http_server_port_range passed")
