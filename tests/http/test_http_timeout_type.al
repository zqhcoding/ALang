#!al
# Guard: http timeout / connectTimeout must be numeric. A non-numeric
# timeout used to silently fall back to the module default, hiding mistyped
# arguments (SPEC 12.3.0 strict typing). The type check fires before any
# connection, so no live server is needed.
import http

for verb : ["get", "post"] {
    failed = false
    try {
        if verb == "get" {
            http.get("http://127.0.0.1:1/x", "abc")
        } else {
            # post layout: (url, body, contentType, headers, timeout, ...)
            http.post("http://127.0.0.1:1/x", "body", "text/plain", {}, "abc")
        }
    } catch e {
        failed = type(e).name == "TypeError" && e.message.contains("timeout must be a number")
    }
    assert(failed, "http." + verb + " non-numeric timeout must raise the guiding TypeError")
}

<: "test_http_timeout_type: PASS"
