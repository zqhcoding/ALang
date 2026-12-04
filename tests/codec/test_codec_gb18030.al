#!al
# Codec module: gb18030 decode/encode. Vectors are cross-checked against
# the normative mapping (the same authority that generated the tables).
# Encoding follows shortest form: ASCII bytes, the 0x80 euro, two-byte
# GBK, then the four-byte linear space.

import codec

# -- 1. ASCII passthrough ---------------------------------------------------------
assert(codec.decode(b"abc 123", "gb18030") == "abc 123", "gb18030 ascii decode")
assert(codec.encode("abc 123", "gb18030").hex() == "61626320313233", "gb18030 ascii encode")

# -- 2. single-byte euro ------------------------------------------------------------
assert(codec.decode(b"\x80", "gb18030") == chr(0x20AC), "gb18030 euro decode")
assert(codec.encode(chr(0x20AC), "gb18030").hex() == "80", "gb18030 euro encode")

# -- 3. two-byte GBK vectors ----------------------------------------------------------
assert(codec.decode(b"\xd6\xd0", "gb18030") == "中", "gb18030 zhong decode")
assert(codec.decode(b"\xb9\xfa", "gb18030") == "国", "gb18030 guo decode")
assert(codec.decode(b"\xa1\xa4", "gb18030") == chr(0xB7), "gb18030 middot decode")
assert(codec.decode(b"\x81\x40", "gb18030") == chr(0x4E02), "gb18030 gbk-ext decode")
assert(codec.encode("中", "gb18030").hex() == "d6d0", "gb18030 zhong encode (shortest form)")
# The trail-byte slot map: 0x80..0xFE occupies the 127 slots after 0x40..0x7E.
# An 0x81 bias collided trail 0x80 with trail 0x7E, so one of the pair decoded
# as the other and the loser was unreachable on encode.
assert(codec.decode(b"\x81\x7e", "gb18030") == chr(0x4E8A), "gb18030 trail 0x7e decode")
assert(codec.decode(b"\x81\x80", "gb18030") == chr(0x4E90), "gb18030 trail 0x80 decode")
assert(codec.encode(chr(0x4E8A), "gb18030").hex() == "817e", "gb18030 trail 0x7e encode")
assert(codec.encode(chr(0x4E90), "gb18030").hex() == "8180", "gb18030 trail 0x80 encode")
assert(codec.encode("国", "gb18030").hex() == "b9fa", "gb18030 guo encode (shortest form)")

# -- 4. four-byte linear space ---------------------------------------------------------
assert(codec.decode(b"\x81\x30\x81\x30", "gb18030") == chr(0x80),
       "gb18030 4-byte linear origin (U+0080)")
assert(codec.decode(b"\x95\x32\x82\x36", "gb18030") == chr(0x20000),
       "gb18030 astral decode (U+20000)")
assert(codec.decode(b"\xe3\x32\x9a\x35", "gb18030") == chr(0x10FFFF),
       "gb18030 astral decode (U+10FFFF)")
assert(codec.encode(chr(0x20000), "gb18030").hex() == "95328236",
       "gb18030 astral encode (U+20000)")
assert(codec.encode(chr(0x10000), "gb18030").hex() == "90308130",
       "gb18030 astral encode (U+10000)")
# U+FFFD has no GBK form: it encodes through the four-byte space
assert(codec.encode(chr(0xFFFD), "gb18030").hex() == "8431a437",
       "gb18030 FFFD encodes via 4-byte space")

# -- 5. malformed input -> U+FFFD -------------------------------------------------------
assert(codec.decode(b"\x81", "gb18030") == chr(0xFFFD), "truncated lead -> FFFD")
assert(codec.decode(b"\xff\xff", "gb18030") == chr(0xFFFD) + chr(0xFFFD),
       "unmapped single bytes -> FFFD each")
assert(codec.decode(b"\x81\xff", "gb18030") == chr(0xFFFD) + chr(0xFFFD),
       "invalid trail -> FFFD then reprocessed lead byte")
# a four-byte form with an invalid third byte replaces per position,
# then the remaining bytes decode individually (0x30 is ASCII '0')
assert(codec.decode(b"\x81\x30\x20\x30", "gb18030") ==
    chr(0xFFFD) + "0 0", "broken 4-byte form -> FFFD + reprocessed bytes")

# -- 6. round-trip fidelity ---------------------------------------------------------------
sample = "Hi 中文 € · " + chr(0x20000) + " mixed\n\t"
assert(codec.decode(codec.encode(sample, "gb18030"), "gb18030") == sample,
       "gb18030 round-trip")

# -- 7. mixed-script buffer round-trips byte-identically ------------------------------------
buf = "func 主() {\n\treturn 1\n}\n"
raw = codec.encode(buf, "gb18030")
assert(codec.decode(raw, "gb18030") == buf, "gb18030 buffer round-trip")
assert(raw.hex() == codec.encode(codec.decode(raw, "gb18030"), "gb18030").hex(),
       "gb18030 encode is stable across round-trips")

print("test_codec_gb18030: all assertions passed")
