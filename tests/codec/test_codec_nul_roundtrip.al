#!al
# Guard: codec.decode returns length-carried strings - an embedded U+0000
# survives with its true byte length, and the bytes-safe encode round-trips
# it without loss across utf-8, utf-16le and latin-1 (the old C-string
# return truncated the decoded text at the first NUL).

import codec

d = codec.decode(b"\x61\x00\x62", "utf-8")
assert(d.len == 3, %"decode must keep the NUL, saw len {d.len}")
assert(codec.encode(d, "utf-8") == b"\x61\x00\x62", "decode/encode round-trips the NUL bytes")

d16 = codec.decode(b"\x41\x00\x00\x00\x42\x00", "utf-16le")
assert(d16.len == 3, %"utf-16le decode keeps the NUL unit, saw len {d16.len}")
assert(codec.encode(d16, "utf-16le") == b"\x41\x00\x00\x00\x42\x00", "utf-16le round-trip preserves the NUL unit")

d1 = codec.decode(b"\x00", "latin-1")
assert(d1.len == 1, %"latin-1 decode keeps U+0000, saw len {d1.len}")
assert(codec.encode(d1, "latin-1") == b"\x00", "latin-1 round-trip")

mixed = "pre\x00post"
assert(codec.decode(codec.encode(mixed, "utf-8"), "utf-8") == mixed, "a literal NUL round-trips through utf-8")
assert(codec.decode(codec.encode(mixed, "utf-16le"), "utf-16le") == mixed, "a literal NUL round-trips through utf-16le")
assert(codec.decode(codec.encode(mixed, "latin-1"), "latin-1") == mixed, "a literal NUL round-trips through latin-1")

print("codec NUL round-trip guard complete")
