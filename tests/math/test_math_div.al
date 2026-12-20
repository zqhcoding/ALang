#!al
# math.div: the exact integer quotient, truncating toward zero. Truncation
# keeps the identity a == b * div(a, b) + a % b with the C-style %, and the
# result stays exact for magnitudes where int(a / b) round-trips through a
# float and goes wrong (above 2^53).
import math

assert(math.div(7, 2) == 3)
assert(math.div(-7, 2) == -3)
assert(math.div(7, -2) == -3)
assert(math.div(-7, -2) == 3)
assert(math.div(0, 5) == 0)
assert(math.div(20, 5) == 4)

# identity with % across sign combinations
pairs = [[7, 2], [-7, 2], [7, -2], [-7, -2], [100, 7], [-100, 7], [0, 3]]
for pair : pairs {
    a = pair[0]
    b = pair[1]
    assert(a == b * math.div(a, b) + a % b, "identity holds for " + str(a) + " % " + str(b))
}

# exactness above 2^53: int(a / b) round-trips through a float and is off by
# one here; math.div stays exact
big = 9007199254740993
assert(math.div(big, 1) == big, "exact quotient above 2^53")
assert(int(big / 1) != big, "the float round-trip loses precision at this magnitude")

# a zero divisor raises ZeroDivisionError
caught = ""
try {
    math.div(1, 0)
} catch e {
    caught = str(e)
}
assert(caught.find("division by zero") >= 0, "zero divisor raises, got: " + caught)

# INT64_MIN / -1 overflows int64 and raises OverflowError
minV = -9223372036854775808
caught = ""
try {
    math.div(minV, -1)
} catch e {
    caught = str(e)
}
assert(caught.find("out of int64 range") >= 0, "INT64_MIN / -1 raises, got: " + caught)

# non-int arguments are rejected
caught = ""
try {
    math.div(1.5, 2)
} catch e {
    caught = str(e)
}
assert(caught.find("int arguments") >= 0, "float arguments rejected, got: " + caught)

<: "math-div PASS"
