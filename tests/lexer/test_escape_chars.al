#!al
# Lexer: string escape sequences (SPEC 16.1.4 escape table + \xNN/\u/\U/octal/\e)
# Every documented escape must produce the exact character; \xNN and octal
# produce codepoint U+00NN in strings (values >= 0x80 are UTF-8 encoded by
# the lexer, so "\xe9" == chr(0xE9)); \u/\U decode into UTF-8 codepoints.

# the 11 documented escapes, verified against chr() codepoints
assert("\n" == chr(10))
assert("\r" == chr(13))
assert("\t" == chr(9))
assert("\v" == chr(11))
assert("\a" == chr(7))
assert("\b" == chr(8))
assert("\f" == chr(12))
assert("\?" == "?")
assert("\'" == "'")
assert("\"" == "\"")
assert("\\" == "\\")

# \e ESC escape (U+001B), strings and bytes
assert("\e" == chr(27))
assert(len("\e") == 1)
assert(b"\e" == b"\x1b")

# each escape is exactly ONE character long
assert(len("\n") == 1)
assert(len("\t") == 1)
assert(len("\\") == 1)
assert(len("\?") == 1)
assert(len("\e") == 1)

# \x hex escapes: ASCII range
assert("\x41" == "A")
assert("\x41\x42" == "AB")
assert("\x7f" == chr(127))

# \x hex escapes: >= 0x80 encoded as 2-byte UTF-8 codepoint
assert("\x80" == chr(128))
assert("\xe9" == chr(0xE9))
assert(len("\xe9") == 1)
assert("\xff" == chr(255))

# \u unicode escapes: 4 hex digits, UTF-8 encoded codepoints
assert("\u0041" == "A")
assert("\u00e9" == chr(0xE9))
assert("\u4f60" == chr(0x4F60))
assert("\u4f60\u597d" == "\u4f60" + "\u597d")
assert(len("\u4f60\u597d") == 2)
assert("\u0000" == chr(0))
assert("\u0000".len == 1)

# \U unicode escapes: 8 hex digits, full Unicode range
assert("\U00000041" == "A")
assert("\U000000e9" == chr(0xE9))
assert("\U0001F600" == chr(0x1F600))
assert(len("\U0001F600") == 1)
assert("\U0010FFFF" == chr(0x10FFFF))

# surrogate pairs combine into one astral codepoint; lone surrogates are
# rejected (test_escape_u_lone_surrogate.expected)
assert("\uD83D\uDE00" == chr(0x1F600))
assert(len("\uD83D\uDE00") == 1)
assert("\uD83D\uDE00" == "\U0001F600")

# octal escapes: 1-3 digits, codepoint semantics in strings
assert("\101" == "A")
assert("\012" == "\n")
assert("\0" == chr(0))
assert("\0".len == 1)
assert("\7" == chr(7))
assert("\200" == chr(128))
assert("\377" == chr(255))
assert("a\0b".len == 3)

# octal in bytes literals: raw bytes
assert(b"\101" == b"A")
assert(b"\0" == b"\x00")
assert(b"\377" == b"\xff")
assert(b"\012" == b"\x0a")
assert(b"a\0b" == b"a\x00b")

# \u/\U are rejected in bytes literals (test_escape_u_bytes_reject.expected);
# bytes keep \xNN and octal raw-byte semantics
assert(b"\xC3\xA9" == "\u00e9".bytes())

# escapes work in single-quoted strings too
assert('\t' == "\t")
assert('\x41' == "A")
assert('\u0041' == "A")
assert('\U0001F600' == "\U0001F600")
assert('\101' == "A")
assert('\e' == "\e")

# \x00 NUL byte in string literals: the byte survives the constant pool
# (regression guard in test_nul_byte_string.al).
# NOTE: `and`/`or` are not ALang operators (SPEC 16.5) - use && / ||.
# Unknown escapes are rejected (test_escape_unknown.expected);
# incomplete/invalid \x are rejected (test_escape_x_*.expected);
# incomplete/invalid/lone-surrogate \u, out-of-range \U, out-of-range octal
# and bytes \u are rejected (test_escape_u_*.expected etc.).

<: "escape chars PASS"
