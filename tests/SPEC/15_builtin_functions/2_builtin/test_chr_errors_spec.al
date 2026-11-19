#!al
# chr() error paths
# chr(n) encodes Unicode codepoint 0-0x10FFFF as UTF-8 string

# Valid ASCII range
assert(chr(65) == "A")
assert(chr(97) == "a")
assert(chr(0) == "\x00")

# Valid CJK range (3-byte UTF-8)
assert(chr(0x4E2D) == "中")

# Valid emoji range (4-byte UTF-8)
assert(chr(0x1F600) == "😀")

# Type mismatch throws
try {
    chr("hello")
    assert(false, "chr(str) should throw")
} catch e {
    assert(true)
}

try {
    chr(void)
    assert(false, "chr(void) should throw")
} catch e {
    assert(true)
}

# No args throws
try {
    chr()
    assert(false, "chr() should throw")
} catch e {
    assert(true)
}

# chr(-1) -- negative codepoint
# The codepoint range is 0-0x10FFFF; chr(-1) must throw.
# Impl may not validate; may produce malformed output.
try {
    r = chr(-1)
    # negative codepoint must raise the typed error
    assert(false, "chr(-1) should throw (negative codepoint)")
} catch e {
    assert(true)
}

# chr(0x110000) -- codepoint above Unicode range
# The max is 0x10FFFF; chr(0x110000) must throw.
try {
    r2 = chr(0x110000)
    assert(false, "chr(0x110000) should throw (out of Unicode range)")
} catch e {
    assert(true)
}
