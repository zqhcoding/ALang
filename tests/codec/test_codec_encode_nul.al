#!al
# Codec module: encode must honor embedded U+0000. The latin-1 contract is
# one-to-one ("codepoints <= U+00FF write directly") and ALang strings
# carry NUL, so a 3-codepoint string must encode to 3 bytes.
# Repro for reviews/issues/issue_283: the native adapter staged the
# input through a C-string (`std::string utf8 = args[0].value.strVal`),
# so every encode path truncated at the first NUL byte (encode("A\0B",
# "latin-1") produced len=1 "41" instead of len=3 "410042"). The utf-8
# path truncated identically (same C-string staging of the input
# argument). The decode-side truncation is a documented platform
# note and is NOT asserted here; the encode side carries
# no such note and contradicts the one-to-one contract.

import codec

enc = codec.encode("A\x00B", "latin-1")
assert(enc.len == 3, %"encode keeps the NUL byte (latin-1): len={enc.len} hex={enc.hex()}")
assert(enc.hex() == "410042", "encode latin-1 bytes exact")

enc8 = codec.encode("A\x00B", "utf-8")
assert(enc8.len == 3, %"encode keeps the NUL byte (utf-8): len={enc8.len}")
assert(enc8.hex() == "410042", "encode utf-8 bytes exact")

# The wire-framing shape that motivated the case: a WebSocket binary
# header whose 64-bit length field contains zero bytes. A byte-builder on
# top of latin-1 encode cannot exist while the NUL truncates.
ints = [0x81, 127, 0, 0, 0, 0, 0, 1, 0x11, 0x70]
s = ""
for v : ints {
    s += chr(v)
}
frame = codec.encode(s, "latin-1")
assert(frame.len == 10, %"byte-list build survives NUL: len={frame.len} hex={frame.hex()}")
assert(frame.hex() == "817f0000000000011170", "frame header bytes exact")

print("test_codec_encode_nul: all assertions passed")
