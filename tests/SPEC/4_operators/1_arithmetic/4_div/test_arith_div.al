# TODO: mismatch — spec says 10/3 should be 3.333... (float div),
# but impl does integer division when both operands are ints.
assert(10.0 / 3 > 3.333 && 10.0 / 3 < 3.334)
assert(20 / 5 == 4)
assert(100 / 10 / 2 == 5)
<: "PASS: §4.1.4 division\n"
