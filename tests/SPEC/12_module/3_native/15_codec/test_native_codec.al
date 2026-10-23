#!al
# SPEC mirror for section 12.3.15 (codec module). Thin assertions over
# the documented API contract: names, per-encoding semantics, replacement
# behavior, and error types. Deep vectors live in tests/codec/.

import codec
import fs

# -- names() (SPEC table) --------------------------------------------------------
ns = codec.names()
assert(ns.len == 5 && ns[0] == "utf-8" && ns[1] == "utf-16le" &&
    ns[2] == "utf-16be" && ns[3] == "latin-1" && ns[4] == "gb18030",
    "names() must list the five documented encodings")

# -- gb18030 shortest-form encoding (SPEC: ASCII -> euro -> 2-byte -> 4-byte) ------
assert(codec.encode("abc", "gb18030").hex() == "616263", "ASCII single bytes")
assert(codec.encode(chr(0x20AC), "gb18030").hex() == "80", "0x80 euro")
assert(codec.encode("中", "gb18030").hex() == "d6d0", "two-byte GBK preferred")
assert(codec.encode(chr(0x20000), "gb18030").hex() == "95328236",
       "four-byte linear space for the astral plane")

# -- replacement semantics (SPEC: invalid positions -> U+FFFD) ---------------------
assert(codec.decode(b"\xff", "gb18030") == chr(0xFFFD), "unmapped single byte")
assert(codec.decode(b"\xff", "utf-8") == chr(0xFFFD), "invalid utf-8 byte")
assert(codec.decode(b"\x2a\x00", "utf-16le") == "*", "utf-16 unit decode")

# -- BOM is data (SPEC: not stripped, not generated) ---------------------------------
assert(codec.decode(b"\xff\xfe*\x00", "utf-16le") == chr(0xFEFF) + "*",
       "utf-16le BOM passes through as data")

# -- latin-1 substitution (SPEC: unmappable -> '?') ------------------------------------
assert(codec.encode("中", "latin-1").hex() == "3f", "unmappable code point -> '?'")

# -- errors (SPEC table) -----------------------------------------------------------
threw = ""
try {
    codec.decode(b"x", "unknown-codec")
} catch e : ValueError {
    threw = "ValueError"
}
assert(threw == "ValueError", "unknown encoding name -> ValueError")

threw = ""
try {
    codec.encode(42, "utf-8")
} catch e : TypeError {
    threw = "TypeError"
}
assert(threw == "TypeError", "non-str input -> TypeError")

# -- documented file round-trip flow (SPEC example) ---------------------------------
path = "/tmp/spec_codec_roundtrip.txt"
text = "规范中文 € mixed"
fs.writeBytes(path, codec.encode(text, "gb18030"))
assert(codec.decode(fs.readBytes(path), "gb18030") == text, "file round-trip")
fs.removeFile(path)

print("SPEC 12.3.15 codec: all assertions passed")
