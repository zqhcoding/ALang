#!al
# Codec module: utf-8 decode/encode semantics. The replacement behavior
# must match the builtin bytes.decode("utf-8") exactly (one U+FFFD per
# invalid byte position, overlong/surrogate/truncated sequences rejected).

import codec

# -- 1. ASCII passthrough -------------------------------------------------------
assert(codec.decode(b"hello world", "utf-8") == "hello world", "utf-8 ascii decode")
assert(codec.encode("hello world", "utf-8").hex() == "68656c6c6f20776f726c64", "utf-8 ascii encode")

# -- 2. multibyte content --------------------------------------------------------
assert(codec.decode(b"\xe4\xbd\xa0\xe5\xa5\xbd", "utf-8") == "你好", "utf-8 cjk decode")
assert(codec.encode("你好", "utf-8").hex() == "e4bda0e5a5bd", "utf-8 cjk encode")
assert(codec.decode(b"\xf0\x9f\x98\x80", "utf-8") == chr(0x1F600), "utf-8 astral decode")
assert(codec.encode(chr(0x1F600), "utf-8").hex() == "f09f9880", "utf-8 astral encode")

# -- 3. replacement semantics mirror the builtin --------------------------------
# Each invalid byte position becomes exactly one U+FFFD.
bad = b"ok\xff\xff bad"
assert(codec.decode(bad, "utf-8") == "ok" + chr(0xFFFD) + chr(0xFFFD) + " bad",
       "stray invalid bytes -> one FFFD each")
# builtin equivalence on the same samples
assert(codec.decode(bad, "utf-8") == bad.decode(), "codec matches builtin replace decode")
trunc = b"\xe4\xbd"  # truncated 3-byte prefix
assert(codec.decode(trunc, "utf-8") == trunc.decode(),
       "truncated sequence matches builtin")
overlong = b"\xc0\xaf"
assert(codec.decode(overlong, "utf-8") == overlong.decode(),
       "overlong lead matches builtin")
surrogate = b"\xed\xa0\x80"
assert(codec.decode(surrogate, "utf-8") == surrogate.decode(),
       "surrogate encoding matches builtin")

# -- 4. round-trip fidelity ------------------------------------------------------
sample = "plain 中文 emoji " + chr(0x1F600) + " mixed\n\t"
assert(codec.decode(codec.encode(sample, "utf-8"), "utf-8") == sample,
       "utf-8 round-trip")

# -- 5. utf8 alias ----------------------------------------------------------------
assert(codec.decode(b"\xe4\xbd\xa0", "utf8") == "你", "utf8 alias accepted")

print("test_codec_utf8: all assertions passed")
