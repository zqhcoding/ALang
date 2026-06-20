mask = 1 << 3 | 1 << 1
assert(mask == 10)
assert(((5 & 3) | (2 ^ 1)) == 3)
assert(((1 << 3) & 15) == 8)
assert((1 | 2 | 4 | 8) == 15)
<: "PASS: §4.3.7 mixed bitwise\n"
