#!al
# SPEC §18.6: ord() error paths
# ord(s) decodes first UTF-8 char to codepoint

# Valid ASCII
assert(ord("A") == 65)
assert(ord("a") == 97)

# Valid multi-byte UTF-8
assert(ord("中") == 0x4E2D)
assert(ord("é") == 0xE9)

# ord of multi-char string returns first char's codepoint (per SPEC)
assert(ord("AB") == 65)

# ord of empty string throws
try {
    ord("")
    assert(false, "ord('') should throw")
} catch e {
    assert(true)
}

# Type mismatch throws
try {
    ord(42)
    assert(false, "ord(int) should throw")
} catch e {
    assert(true)
}

try {
    ord(void)
    assert(false, "ord(void) should throw")
} catch e {
    assert(true)
}

try {
    ord(true)
    assert(false, "ord(bool) should throw")
} catch e {
    assert(true)
}

# No args throws
try {
    ord()
    assert(false, "ord() should throw")
} catch e {
    assert(true)
}
