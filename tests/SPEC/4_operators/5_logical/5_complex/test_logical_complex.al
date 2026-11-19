x = 5
assert((x > 0 && x < 10) || x == -1)
assert(true && false || true)
assert(false || true && true)
assert((true && false) || true)
assert(true && (false || true))
assert(not (true && false))
assert(not false && not false)
<: "PASS: complex logical expressions\n"
