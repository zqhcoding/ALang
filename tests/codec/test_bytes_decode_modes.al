#!al
# Guard: bytes.decode error modes must actually differ (issue: "ignore"
# decoded exactly like "replace" - the validated mode strings were plumbed
# nowhere). ignore drops invalid bytes; replace emits U+FFFD; strict throws.
ok = false
try {
    b"ab\xFFcd".decode("utf-8", "ignore") == "abcd"
    ok = true
} catch e {
    ok = false
}
assert(ok, "ignore mode decodes")

r1 = b"ab\xFFcd".decode("utf-8", "ignore")
assert(r1 == "abcd", "ignore drops the invalid byte, got len " + str(r1.len))

r2 = b"ab\xFFcd".decode("utf-8", "replace")
assert(r2 == "ab\uFFFDcd", "replace keeps the U+FFFD emission, got " + r2)

r3 = b"ab\xFFcd".decode("utf-8")
assert(r3 == "ab\uFFFDcd", "default stays replace")

strictFailed = false
try {
    b"ab\xFFcd".decode("utf-8", "strict")
} catch e {
    strictFailed = true
}
assert(strictFailed, "strict still throws on invalid bytes")

<: "test_bytes_decode_modes: PASS"
