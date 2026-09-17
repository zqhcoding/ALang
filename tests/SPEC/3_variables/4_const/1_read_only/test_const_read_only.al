#!al
# SPEC 3.4.1: const creates a read-only binding. Reads and all supported
# declaration forms work; every write path is rejected at compile time
# (negative pins live in tests/functions/test_const_*_error.al).
const PI = 3.14
const MAX : int = 100
const PAIR, TRIPLE = [2, 3]
const SUM2 = PAIR + TRIPLE

function Area(r) {
    return PI * r * r
}
assert(Area(1) > 3.13 && Area(1) < 3.15, "const reads fine in functions")
assert(MAX == 100, "annotated const works")
assert(SUM2 == 5, "const from expression and multi const work")

# a const binding survives as a normal read-only value
values = [PI, MAX]
assert(values.len == 2, "const values usable in containers")

<: "PASS: 3.4.1 const read-only binding"
