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
# view truncated at the first NUL (0x00), so the visible prefix carries the
# two replacements produced before the NUL: the truncated 0xC3 lead and the
# never-valid 0xFF. The bytes() accessor carries the whole payload.
replCount = 0
i = resp.body.find("\uFFFD")
while i >= 0 {
    replCount = replCount + 1
    i = resp.body.find("\uFFFD", i + 1)
}
assert(replCount == 2, %"the pre-NUL invalid bytes must each become one U+FFFD, saw {replCount}")
assert(resp.body.find("end") == -1, "the str view must end at the first NUL")

raw = resp.bytes()
assert(raw.len == 11, %"bytes() must carry the raw payload length, got: {raw.len}")
expectRaw = b"ok\xC3\xFF\x00end\x80\xC3\x28"
assert(raw == expectRaw, "bytes() must carry the raw payload unchanged")

good = http.get(%"http://127.0.0.1:{PORT}/valid", timeout=3, connectTimeout=3)
assert(good.body == "héllo→✓", %"valid UTF-8 must pass through untouched, got: {good.body}")
assert(good.body.find("\uFFFD") == -1, "valid UTF-8 must contain no replacement characters")

srv.stop()
print("test_http_body_utf8_replace passed")
