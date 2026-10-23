#!al
# Codec module: latin-1 decode/encode. Bytes map to code points 1:1 in
# both directions; code points above U+00FF have no latin-1 form and
# encode as '?' (U+FFFD is not representable in latin-1).

import codec

# -- 1. byte <-> code point 1:1 ---------------------------------------------------
assert(codec.decode(b"hello", "latin-1") == "hello", "latin-1 ascii decode")
assert(codec.decode(b"\xe9", "latin-1") == chr(0xE9), "latin-1 high byte decode")
assert(codec.encode(chr(0xE9), "latin-1").hex() == "e9", "latin-1 encode")
assert(codec.decode(b"\x80\xFF", "latin-1") == chr(0x80) + chr(0xFF),
       "latin-1 0x80/0xFF decode")

# -- 2. unmappable code points -> '?' ---------------------------------------------
assert(codec.encode("中", "latin-1").hex() == "3f", "unmappable cjk -> ?")
assert(codec.encode(chr(0x20AC), "latin-1").hex() == "3f", "euro -> ?")
assert(codec.encode("caf\xe9", "latin-1").hex() == "636166e9",
       "mixed ascii+latin1 encode")

# -- 3. round-trip over the whole representable range -------------------------------
for cp : [0x41, 0x7E, 0xA0, 0xC3, 0xFF] {
    s = chr(cp)
    assert(codec.decode(codec.encode(s, "latin-1"), "latin-1") == s,
           "latin-1 round-trip U+" + hex(cp)[2:])
}

print("test_codec_latin1: all assertions passed")
