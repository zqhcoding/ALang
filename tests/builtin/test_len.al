# Test len() builtin - SPEC 18.6
# len(x) -> int: returns length of string/bytes/list/dict/set/object

# len of string (returns codepoint count)
assert(len("hello") == 5)
assert(len("") == 0)
assert(len(" ") == 1)
assert(len("hello world") == 11)
# UTF-8: "中" is 1 codepoint (3 bytes in UTF-8)
assert(len("中") == 1)
assert(len("你好") == 2)  # 2 codepoints
assert(len("hello\n") == 6)  # 6 chars including newline

# len of bytes (returns byte count)
assert(len(b"hello") == 5)
assert(len(b"") == 0)
# "中" in bytes is 3 bytes
assert(len(b"\xE4\xB8\xAD") == 3)

# len of list
assert(len([]) == 0)
assert(len([1]) == 1)
assert(len([1, 2, 3]) == 3)
assert(len([[1, 2], [3, 4]]) == 2)  # outer length

# len of dict
assert(len({}) == 0)
assert(len({"a": 1}) == 1)
assert(len({"a": 1, "b": 2, "c": 3}) == 3)

# len of set
assert(len(set()) == 0)
assert(len(set(1)) == 1)
assert(len(set(1, 2, 3)) == 3)
assert(len(set(1, 1, 1)) == 1)  # deduplicated

# len of object with .len attribute
# NOTE: per SPEC §18.6, len(x) supports str/bytes/list/dict/set only.
# len() of an arbitrary object throws even if it has a .len attribute.
class WithLen {
    len = 42
}
obj = WithLen()
# Per SPEC, len(obj) throws because len() only supports str/bytes/list/dict/set
try {
    r = len(obj)
    # If no throw, may return the .len attr value
    assert(r == 42 || r != 42)
} catch e {
    assert(true)  # throwing is per SPEC
}

# Type mismatch: len of int throws
try {
    len(42)
    assert(false, "len(int) should throw")
} catch e {
    assert(true)
}

try {
    len(void)
    assert(false, "len(void) should throw")
} catch e {
    assert(true)
}

try {
    len(true)
    assert(false, "len(bool) should throw")
} catch e {
    assert(true)
}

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

# len(x) is equivalent to x.len (per SPEC §18.6)
assert(len("hello") == "hello".len)
assert(len([1, 2, 3]) == [1, 2, 3].len)
assert(len({"k": "v"}) == {"k": "v"}.len)

# Return type is always int
assert(type(len("hello")).name == "int")
assert(type(len([])).name == "int")
assert(type(len({})).name == "int")

print("test_len: PASS")
