#!al
# SPEC 16.9 time.strftime: output length is not limited (dynamic buffer).
# A long format string must not truncate: every expanded segment appears in
# full and the total length matches the expansion exactly.
import time

ts = 1700000000

# 1) Ordinary output (within the old 256-byte cap) stays correct.
r1 = time.strftime("%Y-%m-%d %H:%M:%S", ts)
assert(r1.len == 19, "ordinary format length, got " + str(r1.len))

# 2) Long format crossing the old 256-byte boundary: 100 x "%Y-%m-%d"
#    expands to 100 date segments of exactly 10 chars each.
longFmt = "head"
i = 0
while i < 100 {
  longFmt = longFmt + " %Y-%m-%d"
  i += 1
}
r2 = time.strftime(longFmt, ts)
tokens = r2.split(" ")
assert(tokens.len == 101, "segment count after 100 expansions, got " + str(tokens.len))
assert(tokens[0] == "head", "leading literal preserved")
assert(tokens[1].len == 10, "each date segment is 10 chars, got " + str(tokens[1].len))

# 3) Far beyond the old cap: 300 x " %Y-%m-%d %H:%M:%S" - each repetition
#    expands to exactly 20 chars (space + date + space + time).
fmt3 = "x"
i = 0
while i < 300 {
  fmt3 = fmt3 + " %Y-%m-%d %H:%M:%S"
  i += 1
}
r3 = time.strftime(fmt3, ts)
assert(r3.len == 1 + 300 * 20, "far-beyond-cap length, got " + str(r3.len))
parts3 = r3.split(" ")
assert(parts3.len == 601, "300 date+time segment pairs, got " + str(parts3.len))
assert(parts3[299].len == 10, "date segment length, got " + str(parts3[299].len))
assert(parts3[300].len == 8, "time segment length, got " + str(parts3[300].len))

# 4) Empty format is still legal and returns "".
assert(time.strftime("", ts) == "", "empty format returns empty string")

# 5) A long literal-only format (no directives) passes through unchanged.
lit = ""
i = 0
while i < 400 {
  lit = lit + "abcdefghij"
  i += 1
}
assert(time.strftime(lit, ts) == lit, "4000-char literal passes through")

<: "PASS"
