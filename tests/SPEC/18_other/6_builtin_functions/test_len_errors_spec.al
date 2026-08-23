#!al
# SPEC §18.6: len() error paths
# len() supports str/bytes/list/dict/set only; len(int/void/bool) throws

# len of int throws
try {
    len(42)
    assert(false, "len(int) should throw")
} catch e {
    assert(true)
}

# len of void throws
try {
    len(void)
    assert(false, "len(void) should throw")
} catch e {
    assert(true)
}

# len of bool throws
try {
    len(true)
    assert(false, "len(bool) should throw")
} catch e {
    assert(true)
}

# len of float throws
try {
    len(3.14)
    assert(false, "len(float) should throw")
} catch e {
    assert(true)
}

# No args throws
try {
    len()
    assert(false, "len() should throw")
} catch e {
    assert(true)
}

# len of object (class instance) throws (per SPEC: only str/bytes/list/dict/set)
class NoLen {
    x = 10
}
obj = NoLen()
try {
    len(obj)
    assert(false, "len(class instance) should throw per SPEC")
} catch e {
    assert(true)
}
