#!al
# Regression guard: NUL bytes in string literals and string equality.
#
# Two defects surfaced while testing escape sequences:
#
# (1) Lexer/constant path drops NUL (and everything after it): "\x00" becomes
#     "" and "a\x00b" becomes "a". UnescapeString itself builds a proper
#     std::string; the truncation happens downstream when the token name is
#     interned/stored via a C-string hop (compiler constant pool).
#     chr(0) (VM-built) is NOT affected (see tests/basic/test_chr_nul_byte.al).
#
# (2) String equality uses C-string semantics: chr(0) == "" is TRUE even
#     though chr(0).len == 1. VM SlotEqual compares like strcmp.
#
# Expected behavior (UTF-8 strings are byte-transparent; U+0000 is the
# single byte 0x00):
#   "\x00".len == 1, "a\x00b".len == 3, chr(0) == "\x00", chr(0) != ""

z = "\x00"
assert(z.len == 1, "\\x00 must keep its NUL byte, got len: " + str(z.len))

abc = "a\x00b"
assert(abc.len == 3, "NUL must not truncate the literal, got len: " + str(abc.len))

c = chr(0)
assert(c.len == 1)
assert(c == z, "chr(0) must equal the \\x00 literal")
assert(!(c == ""), "chr(0) must NOT equal the empty string")
assert(!("" == c), "empty string must NOT equal chr(0)")

<: "NUL byte string PASS"
