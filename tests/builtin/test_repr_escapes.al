#!al
# repr() string escape rules (SPEC 18.6 repr contract):
# - strings render double-quoted; " \ \n \t \r escape conventionally
# - printable codepoints (0x20-0x7E, >= 0xA0) stay raw (CJK, emoji)
# - C0 controls and DEL (0x7F) escape as \xNN; C1 controls as \uXXXX
# - invalid UTF-8 bytes escape byte-wise as \xNN
# - repr output is always re-parseable; embedded NUL never truncates

assert(repr("hello") == "\"hello\"")
assert(repr("") == "\"\"")
assert(repr("a\"b") == "\"a\\\"b\"")
assert(repr("a\\b") == "\"a\\\\b\"")
assert(repr("line\nbreak") == "\"line\\nbreak\"")

# printable non-ASCII stays raw (repr result is a re-parseable literal)
assert(repr("你好") == "\"你好\"")
assert(repr(chr(0x1F600)) == "\"\U0001F600\"")
assert(repr(chr(0xE9)) == "\"\u00e9\"")

# C0 controls -> \xNN (lowercase hex)
assert(repr(chr(0)) == "\"\\x00\"")
assert(repr(chr(1)) == "\"\\x01\"")
assert(repr(chr(27)) == "\"\\x1b\"")

# DEL (0x7F) -> \xNN
assert(repr(chr(127)) == "\"\\x7f\"")

# C1 controls (U+0080-U+009F) -> \uXXXX
assert(repr(chr(0x85)) == "\"\\u0085\"")
assert(repr(chr(0x9F)) == "\"\\u009f\"")

# embedded NUL must not truncate the repr
assert(repr(chr(0) + "a") == "\"\\x00a\"")
assert(repr("a" + chr(0) + "b") == "\"a\\x00b\"")
assert(repr("a" + chr(0) + "b").len == 8)

# the full non-printable set in one re-parseable literal
r = repr(chr(0x85) + chr(0) + chr(127) + "A")
assert(r == "\"\\u0085\\x00\\x7fA\"", r)

<: "repr escapes PASS"
