#!al
# SPEC §18.6: chr() error paths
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

# RED: chr(-1) — negative codepoint
# Per SPEC: range is 0-0x10FFFF. chr(-1) should throw.
# Impl may not validate; may produce malformed output.
try {
    r = chr(-1)
    # Per SPEC, should throw; if not, kept red
    assert(false, "chr(-1) should throw per SPEC (negative codepoint)")
} catch e {
    assert(true)
}

# RED: chr(0x110000) — codepoint above Unicode range
# Per SPEC: max is 0x10FFFF. chr(0x110000) should throw.
try {
    r2 = chr(0x110000)
    assert(false, "chr(0x110000) should throw per SPEC (out of Unicode range)")
} catch e {
    assert(true)
}
