# Test bytes() builtin - SPEC 18.6
# bytes(x) -> bytes: str -> UTF-8 encode; bytes -> bytes (identity)

# bytes from string (UTF-8 encode)
b1 = bytes("hello")
assert(type(b1).name == "bytes")
assert(b1.len == 5)
assert(b1[0] == 104)  # 'h'
assert(b1[4] == 111)  # 'o'

# bytes from non-ASCII string
b2 = bytes("中")  # 3 bytes in UTF-8
assert(b2.len == 3)
assert(b2[0] == 0xE4)
assert(b2[1] == 0xB8)
assert(b2[2] == 0xAD)

# bytes from empty string
b3 = bytes("")
assert(b3.len == 0)

# bytes from bytes (identity)
b4 = bytes(b1)
assert(b4.len == 5)
assert(b4[0] == 104)

# bytes from string with escapes
b5 = bytes("\n")
assert(b5.len == 1)
assert(b5[0] == 10)  # newline

# bytes hex() returns hex string
b6 = bytes("AB")
assert(b6.hex() == "4142")

# bytes decode() returns the string
b7 = bytes("hello")
assert(b7.decode() == "hello")

# Type mismatch: bytes from int throws
try {
    bytes(42)
    assert(false, "bytes(int) should throw")
} catch e {
    assert(true)
}

try {
    bytes(true)
    assert(false, "bytes(bool) should throw")
} catch e {
    assert(true)
}

# bytes from void throws
try {
    bytes(void)
    assert(false, "bytes(void) should throw")
} catch e {
    assert(true)
}

# bytes from list/dict/set throws
try {
    bytes([1, 2])
    assert(false, "bytes(list) should throw")
} catch e {
    assert(true)
}

# bytes from float throws
try {
    bytes(3.14)
    assert(false, "bytes(float) should throw")
} catch e {
    assert(true)
}

# bytes with no args throws
try {
    bytes()
    assert(false, "bytes() should throw")
} catch e {
    assert(true)
}

print("test_bytes: PASS")
