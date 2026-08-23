# Test str() builtin - SPEC 18.6
# str(x) -> str: uses ToString(); bytes -> UTF-8 decode (invalid bytes -> U+FFFD)

# str from int
assert(str(42) == "42")
assert(str(-42) == "-42")
assert(str(0) == "0")
assert(type(str(42)).name == "str")

# str from float
# Note: float-to-str may produce "3.14" or "3.140000..." per impl
s = str(3.14)
assert(type(s).name == "str")
assert(s.contains("3.14"))
# str(0.0) may produce "0.000000" or similar
s_zero = str(0.0)
assert(type(s_zero).name == "str")
assert(s_zero.contains("0"))

# str from bool
assert(str(true) == "true")
assert(str(false) == "false")

# str from string (identity)
assert(str("hello") == "hello")
assert(str("") == "")

# str from void
assert(str(void) == "void")

# str from bytes (UTF-8 decode, invalid bytes -> U+FFFD)
b = b"hello"
assert(str(b) == "hello")

# str from bytes with non-ASCII
b2 = b"\xE4\xB8\xAD"  # UTF-8 for "中"
assert(str(b2) == "中")

# str from bytes with invalid UTF-8 (replacement char)
b3 = b"\xFF\xFE"  # invalid UTF-8
s3 = str(b3)
# Per SPEC: invalid bytes -> U+FFFD replacement character
assert(s3.len > 0)

# str from list (ToString representation)
s4 = str([1, 2, 3])
assert(type(s4).name == "str")
assert(s4.contains("1"))
assert(s4.contains("2"))
assert(s4.contains("3"))

# str from dict
s5 = str({"key": "value"})
assert(type(s5).name == "str")

# str from set
s6 = str(set(1, 2, 3))
assert(type(s6).name == "str")

# Return type is always str
assert(type(str(42)).name == "str")
assert(type(str(3.14)).name == "str")
assert(type(str(true)).name == "str")
assert(type(str(void)).name == "str")

print("test_str: PASS")
