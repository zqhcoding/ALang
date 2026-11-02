#!al

# SPEC 10.10: Byte-level string API

s = "你好"
assert(s.byteLen == 6)                    # UTF-8 encoded total bytes
assert(s.len == 2)                        # codepoint count
assert(s.byte(0) == 228)                  # byte 0 = 0xE4
assert(s.byte(1) == 189)                  # byte 1 = 0xBD
assert(s.bytes() == bytes("你好"))         # bytes object == bytes(s)

# For pure ASCII: s.len == s.byteLen, s.byte(i) == ord(s[i])
ascii = "abc"
assert(ascii.len == ascii.byteLen)
assert(ascii.byteLen == 3)
assert(ascii.byte(0) == 97)
assert(ascii.byte(0) == ord(ascii[0]))

# byte() out of bounds throws
errCaught = false
try {
    s.byte(100)
} catch e {
    errCaught = true
}
assert(errCaught)

<: "PASS: §10.10 byte-level API\n"
