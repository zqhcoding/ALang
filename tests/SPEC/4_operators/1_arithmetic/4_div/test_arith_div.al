#!al
# §4.1.4: Division operator (/)
assert(10 / 3 > 3.333 && 10 / 3 < 3.334)
assert(20 / 5 == 4.0)
assert(100 / 10 / 2 == 5)
assert(7 / 2 == 3.5)
assert(-10 / 3 < -3.333 && -10 / 3 > -3.334)
assert(0 / 5 == 0)
<: "PASS: §4.1.4 division\n"
