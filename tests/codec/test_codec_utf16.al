#!al
# Codec module: utf-16le / utf-16be decode and encode. BOM bytes are NOT
# stripped or emitted here (the codec is a raw transform; hosts own the
# BOM). Unpaired surrogates and dangling trailing bytes become U+FFFD.

import codec

# -- 1. BMP units ----------------------------------------------------------------
assert(codec.decode(b"\x2a\x00", "utf-16le") == "*", "utf-16le bmp decode")
assert(codec.decode(b"\x00\x2a", "utf-16be") == "*", "utf-16be bmp decode")
assert(codec.decode(b"\x2d\x4e", "utf-16le") == "中", "utf-16le cjk decode")
assert(codec.decode(b"\x4e\x2d", "utf-16be") == "中", "utf-16be cjk decode")
assert(codec.encode("中", "utf-16le").hex() == "2d4e", "utf-16le cjk encode")
assert(codec.encode("中", "utf-16be").hex() == "4e2d", "utf-16be cjk encode")

# -- 2. surrogate pairs (astral) ---------------------------------------------------
# U+1F600 = units D83D DE00; LE bytes are 3D D8 00 DE.
assert(codec.decode(b"\x3d\xd8\x00\xde", "utf-16le") == chr(0x1F600),
       "utf-16le surrogate pair decode")
assert(codec.encode(chr(0x1F600), "utf-16le").hex() == "3dd800de",
       "utf-16le surrogate pair encode")
assert(codec.encode(chr(0x1F600), "utf-16be").hex() == "d83dde00",
       "utf-16be surrogate pair encode")

# -- 3. malformed input -> U+FFFD ---------------------------------------------------
unpaired = b"\x00\xd8\x41\x00"  # high surrogate followed by a BMP char
assert(codec.decode(unpaired, "utf-16le") == chr(0xFFFD) + "A",
       "unpaired high surrogate -> FFFD")
dangling = b"\x2a"
assert(codec.decode(dangling, "utf-16le") == chr(0xFFFD),
       "dangling trailing byte -> FFFD")

# lone surrogates cannot exist in an ALang string (chr rejects them,
# string literals reject the escape); the replacement char encodes as
# one utf-16 unit
assert(codec.encode(chr(0xFFFD), "utf-16le").hex() == "fdff",
       "replacement char encodes as one utf-16 unit")

# -- 4. round-trip fidelity ----------------------------------------------------------
sample = "plain 中文 emoji " + chr(0x1F600) + " mixed\n\t"
assert(codec.decode(codec.encode(sample, "utf-16le"), "utf-16le") == sample,
       "utf-16le round-trip")
assert(codec.decode(codec.encode(sample, "utf-16be"), "utf-16be") == sample,
       "utf-16be round-trip")

# -- 5. BOM passes through untouched --------------------------------------------------
assert(codec.decode(b"\xff\xfe*\x00", "utf-16le") == chr(0xFEFF) + "*",
       "BOM is data, not stripped")

print("test_codec_utf16: all assertions passed")
