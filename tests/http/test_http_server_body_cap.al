import http
import time

# A declared request body beyond the server's 64 MB cap is rejected with 413
# before the handler runs, so one oversized POST cannot drive unbounded
# handler work. The transport accumulates the declared body either way; the
# cap bounds what the server does with it.

const PORT = 19154
const CAP = 64 * 1024 * 1024
handled = []

srv = http.server("127.0.0.1", PORT, function(req) {
    handled.append(req["path"])
    return {"status": 200, "body": "should not happen", "contentType": "text/plain"}
})
co { srv.serve() }
time.sleep(0.3)

big = "A".repeat(CAP + 1)
resp = http.post(%"http://127.0.0.1:{PORT}/too-big", big, timeout=30, connectTimeout=3)
assert(resp.status == 413, %"oversized declared body must be 413, got: {resp.status}")
assert(handled.len == 0, %"the handler must not run for a rejected body, ran: {handled.len}")

# a body within the cap reaches the handler normally
okResp = http.post(%"http://127.0.0.1:{PORT}/ok", "small", timeout=10, connectTimeout=3)
assert(okResp.status == 200, %"in-cap body must reach the handler, got: {okResp.status}")

srv.stop()
print("test_http_server_body_cap passed")
