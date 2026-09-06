# chr(0) must produce a 1-byte NUL string, not an empty string.
#
# Bug: the chr() intrinsic built its result with the std::string(const char*)
# constructor, which stops at the first NUL byte. chr(0) therefore returned an
# empty string. Downstream effect: feedInput(chr(0)) -- used as a NUL wakeup
# sentinel by TUI programs -- pushed an empty entry into the VM input queue,
# which readRaw treats as an EOF sentinel; a parked readRaw(1) returned void
# and the caller saw a false EOF.
#
# Observed before the fix:
#   chr(0).len -> 0
#   feedInput(chr(0)); readRaw(1) -> void (EOF sentinel)
# Expected behavior (UTF-8 encodes U+0000 as the single byte 0x00):
#   chr(0).len -> 1
#   feedInput(chr(0)); readRaw(1) -> 1-byte string with ord == 0

# chr(0) is a 1-byte NUL string.
zero = chr(0)
assert(type(zero) == type(""), "chr(0) must return a string")
assert(zero.len == 1, "chr(0).len expected 1, got: " + str(zero.len))
assert(ord(zero) == 0, "ord(chr(0)) expected 0, got: " + str(ord(zero)))

# NUL participates in concatenation without truncating.
joined = "a" + chr(0) + "b"
assert(joined.len == 3, "concat len expected 3, got: " + str(joined.len))
assert(joined[1] == chr(0), "concat middle byte must be the NUL string")

# feedInput(chr(0)) must be readable as a NUL byte, not an EOF sentinel.
feedInput(chr(0))
got = readRaw(1)
assert(got != void, "readRaw(1) after feedInput(chr(0)) returned void (EOF sentinel)")
assert(got.len == 1, "readRaw(1) after feedInput(chr(0)) len expected 1, got: " + str(got.len))
assert(ord(got) == 0, "readRaw(1) after feedInput(chr(0)) expected NUL byte, ord: " + str(ord(got)))

# Boundaries: ASCII, 2/3/4-byte UTF-8 and the max codepoint still round-trip.
assert(chr(65) == "A", "chr(65) must be 'A'")
assert(ord(chr(128512)) == 128512, "emoji codepoint round-trip failed")
assert(chr(128512).len == 1, "4-byte UTF-8 char is a single codepoint")
assert(ord(chr(0x10FFFF)) == 0x10FFFF, "max codepoint round-trip failed")

<: "test_chr_nul_byte: all assertions passed"
