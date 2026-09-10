#!al
# Stage 3 lexer: string escape sequences (SPEC §16.1.4 escape table + \xNN)
# Every documented escape must produce the exact character; \xNN produces
# codepoint U+00NN (values >= 0x80 are UTF-8 encoded by the lexer, so
# "\xe9" == chr(0xE9)).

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

# each escape is exactly ONE character long
assert(len("\n") == 1)
assert(len("\t") == 1)
assert(len("\\") == 1)
assert(len("\?") == 1)

# \x hex escapes: ASCII range
assert("\x41" == "A")
assert("\x41\x42" == "AB")
assert("\x7f" == chr(127))

# \x hex escapes: >= 0x80 encoded as 2-byte UTF-8 codepoint
assert("\x80" == chr(128))
assert("\xe9" == chr(0xE9))
assert(len("\xe9") == 1)
assert("\xff" == chr(255))

# escapes work in single-quoted strings too
assert('\t' == "\t")
assert('\x41' == "A")

# \x00 NUL byte in string literals: currently the byte (and everything after
# it) is dropped from the constant — regression guard in test_nul_byte_string.al.
# NOTE: `and`/`or` are not ALang operators (SPEC §16.5) — use && / ||.
# Unknown escapes are rejected (test_escape_unknown.expected);
# incomplete/invalid \x are rejected (test_escape_x_*.expected).

<: "escape chars PASS"
