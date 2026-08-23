#!al
# SPEC §18.6: type conversion error paths

# int("abc") throws
try {
    int("abc")
    assert(false, "int('abc') should throw")
} catch e {
    assert(true)
}

# int("") throws
try {
    int("")
    assert(false, "int('') should throw")
} catch e {
    assert(true)
}

# int(void) throws
try {
    int(void)
    assert(false, "int(void) should throw")
} catch e {
    assert(true)
}

# int([1, 2]) throws
try {
    int([1, 2])
    assert(false, "int(list) should throw")
} catch e {
    assert(true)
}

# float("xyz") throws
try {
    float("xyz")
    assert(false, "float('xyz') should throw")
} catch e {
    assert(true)
}

# float(void) throws
try {
    float(void)
    assert(false, "float(void) should throw")
} catch e {
    assert(true)
}

# bytes(42) throws
try {
    bytes(42)
    assert(false, "bytes(int) should throw")
} catch e {
    assert(true)
}

# bytes(void) throws
try {
    bytes(void)
    assert(false, "bytes(void) should throw")
} catch e {
    assert(true)
}

# bytes() with no args throws
try {
    bytes()
    assert(false, "bytes() should throw")
} catch e {
    assert(true)
}

# bytes(float) throws
try {
    bytes(3.14)
    assert(false, "bytes(float) should throw")
} catch e {
    assert(true)
}

# bytes(list) throws
try {
    bytes([1, 2])
    assert(false, "bytes(list) should throw")
} catch e {
    assert(true)
}
