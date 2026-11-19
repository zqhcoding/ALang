#!al
# Integer boundary pins for operator behavior (64-bit two's complement):
# wraparound on + - * is established implementation behavior (see
# tests/basic/test_int64_boxing_boundary.al), % with the INT64_MIN edge,
# the 1<<63 wrap from the bitwise contract, and int->float promotion rounding at 2^53.

maxInt = 9223372036854775807
minInt = -9223372036854775807 - 1

# wraparound pins (silent, two's complement)
assert(maxInt + 1 == minInt)
assert(-9223372036854775807 - 2 == maxInt)
assert(minInt * -1 == minInt, "INT64_MIN negation wraps to itself")

# INT64_MIN % -1 must be 0, not SIGFPE
assert(minInt % -1 == 0)
assert(maxInt % -1 == 0)
assert(minInt % maxInt == -1)

# shift wrap (1 << 63 == INT64_MIN)
assert(1 << 63 == minInt)
assert(minInt << 1 == 0)

# int -> float promotion rounds at 2^53 (IEEE754 double mantissa)
assert((1 << 53) + 1 == 9007199254740992.0, "2^53+1 rounds to 2^53 as double")
assert((1 << 53) == 9007199254740992.0)
assert((1 << 52) + 1 == 4503599627370497.0, "below 2^53 integers stay exact")

# division still true division at the edges
assert(maxInt / 1 == 9223372036854775808.0)

<: "int-bounds-ops OK"
