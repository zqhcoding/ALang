# SPEC §18.6: int("08") throws ValueError (invalid octal); int hex/octal; bool truthiness; len codepoints
# Edge case tests for builtin type conversion and checking

# Test 1: int("0x1F") parses as hex (base autodetect)
assert(int("0x1F") == 31, "int('0x1F') should be 31, got: " + str(int("0x1F")))

# Test 2: int("017") parses as octal (base autodetect)
assert(int("017") == 15, "int('017') should be 15 (octal), got: " + str(int("017")))

# Test 3: int("08") throws ValueError (invalid octal - 8 is not a valid octal digit)
# SPEC says: "0 prefix but with invalid octal digits (like "08"/"09") throws ValueError"
try {
  int("08")
  assert(false, "int('08') should throw ValueError (invalid octal)")
} catch e : ValueError {
  # expected
} catch e {
  assert(false, "should throw ValueError, got: " + str(type(e).name))
}

# Test 4: int("09") throws ValueError (invalid octal)
try {
  int("09")
  assert(false, "int('09') should throw ValueError")
} catch e : ValueError {
  # expected
} catch e {
  assert(false, "should throw ValueError, got: " + str(type(e).name))
}

# Test 5: int("42") parses as decimal
assert(int("42") == 42)

# Test 6: int("invalid") throws ValueError
try {
  int("invalid")
  assert(false, "int('invalid') should throw ValueError")
} catch e : ValueError {
  # expected
} catch e {
  assert(false, "should throw ValueError, got: " + str(type(e).name))
}

# Test 7: int(3.7) truncates toward zero
assert(int(3.7) == 3)
assert(int(-3.7) == -3, "int(-3.7) should truncate to -3, got: " + str(int(-3.7)))
# Test 8: int(true) returns 1, int(false) returns 0
assert(int(true) == 1)
assert(int(false) == 0)

# Test 9: bool truthiness table
assert(bool(0) == false)
assert(bool(0.0) == false)
assert(bool("") == false)        # empty string
assert(bool("x") == true)        # non-empty string
assert(bool([]) == false)        # empty list
assert(bool([1]) == true)        # non-empty list
assert(bool({}) == false)        # empty dict
assert(bool({"a":1}) == true)    # non-empty dict
assert(bool(void) == false)      # void is false
assert(bool(1) == true)
assert(bool(1.0) == true)

# Test 10: len returns codepoint count for strings (not byte count)
assert(len("hello") == 5)         # ASCII
assert(len("你好") == 2, "len('你好') should be 2 (codepoints), got: " + str(len("你好")))
assert(len("🀄") == 1, "len('🀄') should be 1 (1 codepoint), got: " + str(len("🀄")))

# Test 11: len on various containers
assert(len([1, 2, 3]) == 3)
assert(len([]) == 0)
assert(len({"a":1, "b":2}) == 2)
assert(len(b"\x00\xFF\x42") == 3)  # bytes length

# Test 12: chr/ord round-trip
assert(chr(65) == "A")
assert(ord("A") == 65)
assert(chr(0x4E2D) == "中")
assert(ord("中") == 20013)

# Test 13: chr(0) returns null character
c = chr(0)
assert(type(c).name == "str")

# Test 14: chr out of range raises ValueError (was: returned empty string —
# silently dropping the failure; the full int64 heap-boxed values made the
# old int32 truncation reachable, so the range is now validated)
try {
  chr(0x110000)
  assert(false, "chr(>0x10FFFF) should raise ValueError")
} catch e {
  # expected
}

# Test 15: ord on empty string throws
try {
  ord("")
  assert(false, "ord('') should throw")
} catch e {
  # expected
}

# Test 16: float parsing
assert(float("2.5") == 2.5)
assert(float("3") == 3.0)
assert(float("-1.5") == -1.5)

# Test 17: float parse failure throws
try {
  float("invalid")
  assert(false, "float('invalid') should throw")
} catch e {
  # expected
}

# Test 18: str conversion
assert(str(42) == "42")
assert(str(3.14).contains("3.14"))  # float formatting via ToString (SPEC 18.6), same as print
assert(str(true) == "true")
assert(str(void) == "void")

# Test 19: bytes conversion
b = bytes("hello")
assert(type(b).name == "bytes")
assert(b.len == 5)
assert(b[0] == 104)  # 'h' = 104

# Test 20: bytes from bytes (identity)
b1 = bytes(b"\x00\xFF")
b2 = bytes(b1)
assert(b2.len == 2)
assert(b2[1] == 255)

print("test_builtin_edge_cases: all tests passed")
