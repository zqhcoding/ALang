#!al

# 9.3.8: octal escapes \0..\377 and \e (ESC)

# 1-3 octal digits; strings use codepoint semantics (U+00NN, UTF-8 encoded
# when >= 0x80)
assert("\101" == "A")
assert("\012" == "\n")
assert("\7" == chr(7))
assert("\0" == chr(0))
assert("\0".len == 1)
assert("\200" == chr(128))
assert("\377" == chr(255))
assert("a\0b".len == 3)
assert("" != "\0")

# bytes literals: raw bytes
assert(b"\101" == b"A")
assert(b"\0" == b"\x00")
assert(b"\377" == b"\xff")
assert(b"\012" == b"\x0a")

# \e produces ESC (U+001B)
assert("\e" == chr(27))
assert(len("\e") == 1)
assert(b"\e" == b"\x1b")

# values above \377 are compile errors
# (guard: tests/lexer/test_escape_octal_range.expected)

<: "PASS: 9.3.8 escape octal\n"
