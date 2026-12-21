#!al
# Guard: the digest module computes the standard message digests and HMAC
# values over OpenSSL. The expected values are the published test vectors.
import digest

# Message digests, over str and over bytes.
assert(digest.md5("") == "d41d8cd98f00b204e9800998ecf8427e", "md5 of the empty input")
assert(digest.md5("abc") == "900150983cd24fb0d6963f7d28e17f72", "md5 of abc")
assert(digest.md5(b"abc") == "900150983cd24fb0d6963f7d28e17f72", "md5 over bytes")
assert(digest.sha1("abc") == "a9993e364706816aba3e25717850c26c9cd0d89d", "sha1 of abc")
assert(digest.sha256("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855", "sha256 of the empty input")
assert(digest.sha256("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", "sha256 of abc")
assert(digest.sha256("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq") ==
    "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1", "sha256 of the two-block vector")
assert(digest.sha512("abc") ==
    "ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a2192992a274fc1a836ba3c23a3feebbd454d4423643ce80e2a9ac94fa54ca49f",
    "sha512 of abc")

# HMAC, published values for the key "key".
message = "The quick brown fox jumps over the lazy dog"
assert(digest.hmacSha256("key", message) == "f7bc83f430538424b13298e6aa6fb143ef4d59a14946175997479dbc2d1a3cd8",
    "hmac-sha256 vector")
assert(digest.hmacSha256(b"key", b"The quick brown fox jumps over the lazy dog") ==
    "f7bc83f430538424b13298e6aa6fb143ef4d59a14946175997479dbc2d1a3cd8", "hmac-sha256 over bytes")
assert(digest.hmacSha512("key", message) ==
    "b42af09057bac1e2d41708e48a902e09b5ff7f12ab428a4fe86653c73dd248fb82f948a549f7b791a5b41915ee4d1ec3935357e4e2317250d0372afa2ebeeb3a",
    "hmac-sha512 vector")

# A different key changes the result.
assert(digest.hmacSha256("Key", message) != digest.hmacSha256("key", message), "the key takes part in hmac")

# Wrong argument types are rejected.
failed = false
try {
    digest.sha256(42)
} catch e : TypeError {
    failed = true
}
assert(failed, "a non-string argument raises TypeError")
failed = false
try {
    digest.hmacSha256("key")
} catch e : TypeError {
    failed = true
}
assert(failed, "a missing hmac argument raises TypeError")

<: "PASS digest"
