#!al
# SPEC 16.18: digest computes the published digests over str and bytes.
import digest

assert(digest.sha256("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad")
assert(digest.md5(b"abc") == "900150983cd24fb0d6963f7d28e17f72")
assert(digest.hmacSha256("key", "message") == "6e9ef29b75fffc5b7abae527d58fdadb2fe42e7219011976917343065f58ed4a")
<: "PASS: digest\n"
