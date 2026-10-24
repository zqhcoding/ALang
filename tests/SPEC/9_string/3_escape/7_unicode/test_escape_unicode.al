#!al

# 9.3.7: Unicode escapes \uXXXX / \UXXXXXXXX

# 4-digit \u produces the codepoint, UTF-8 encoded
s = "\u4f60\u597d"
assert(s.len == 2)
assert(s == chr(0x4F60) + chr(0x597D))
assert(s == "你好")
assert("\u0041" == "A")
assert("\u00e9" == chr(0xE9))
assert("\u0000" == chr(0))

# 8-digit \U covers the full Unicode range
assert("\U00000041" == "A")
assert("\U0001F600" == chr(0x1F600))
assert(len("\U0001F600") == 1)
assert("\U0010FFFF" == chr(0x10FFFF))

# surrogate pairs combine into one astral codepoint
assert("\uD83D\uDE00" == chr(0x1F600))
assert("\uD83D\uDE00" == "\U0001F600")
assert(len("\uD83D\uDE00") == 1)

# works in single-quoted strings and f-strings
assert('\u4f60' == "你")
assert(%"x\u0021" == "x!")

# lone surrogates and out-of-range \U are compile errors
# (guards: tests/lexer/test_escape_u4_lone_surrogate.expected,
#  tests/lexer/test_escape_u8_range.expected)

<: "PASS: 9.3.7 escape unicode\n"
