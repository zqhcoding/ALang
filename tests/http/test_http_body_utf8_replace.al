import http
import time

# Response.body is the UTF-8 text view of the response bytes: byte sequences
# that are not valid UTF-8 are replaced with U+FFFD instead of surfacing raw
# mojibake. .bytes() exposes the raw payload unchanged for binary consumers.

const PORT = 19153
srv = http.server("127.0.0.1", PORT, function(req) {
    if req["path"] == "/invalid" {
        # "ok" + a lone 0xC3 (truncated 2-byte sequence) + 0xFF (never valid)
        # + "end" + a reversed-order continuation byte 0x80 followed by a
        # lead byte (swapped pair)
        return {"status": 200, "body": b"ok\xC3\xFF\x00end\x80\xC3\x28", "contentType": "text/plain"}
    }
    if req["path"] == "/valid" {
        # "hello" with e-acute, an arrow and a check mark: valid UTF-8 incl. a 4-byte sequence
        return {"status": 200, "body": "héllo→✓", "contentType": "text/plain"}
    }
    return {"status": 404, "body": "Not Found"}
})
co { srv.serve() }
time.sleep(0.3)

resp = http.get(%"http://127.0.0.1:{PORT}/invalid", timeout=3, connectTimeout=3)
assert(resp.status == 200, "invalid-utf8 route must answer 200")
# U+FFFD is the three-byte EF BF BD sequence. The str body is the UTF-8 text
# view of the whole payload, length-carried like every module string: each of
# the four invalid sequences (truncated 0xC3 lead, never-valid 0xFF, orphan
# continuation 0x80, lead 0xC3 on a non-continuation 0x28) becomes exactly one
# U+FFFD, and the NUL plus everything after it survive intact. The bytes()
# accessor carries the raw payload unchanged.
replCount = 0
i = resp.body.find("\uFFFD")
while i >= 0 {
    replCount = replCount + 1
    i = resp.body.find("\uFFFD", i + 1)
}
assert(replCount == 4, %"every invalid byte must become one U+FFFD, saw {replCount}")
expectBody = "ok\uFFFD\uFFFD\x00end\uFFFD\uFFFD("
assert(resp.body == expectBody, %"the str view must carry the whole sanitized payload, saw len {resp.body.len}")
assert(resp.body.len == 11, %"the str view length counts the preserved NUL, saw {resp.body.len}")

raw = resp.bytes()
assert(raw.len == 11, %"bytes() must carry the raw payload length, got: {raw.len}")
expectRaw = b"ok\xC3\xFF\x00end\x80\xC3\x28"
assert(raw == expectRaw, "bytes() must carry the raw payload unchanged")

good = http.get(%"http://127.0.0.1:{PORT}/valid", timeout=3, connectTimeout=3)
assert(good.body == "héllo→✓", %"valid UTF-8 must pass through untouched, got: {good.body}")
assert(good.body.find("\uFFFD") == -1, "valid UTF-8 must contain no replacement characters")

srv.stop()
print("test_http_body_utf8_replace passed")
