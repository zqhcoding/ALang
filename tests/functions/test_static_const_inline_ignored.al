#!al
# Positive pins: modifier keywords. static/inline stay silent no-ops (parse,
# declare, impose no constraint); const creates a read-only binding (spec
# 3.4.1) -- its write rejections are pinned in tests/functions/test_const_*.

const c = 5
assert(c == 5, "const declares and reads fine (writes rejected, see negatives)")

static y = 1
y = 2
assert(y == 2, "static imposes no constraint")

inline z = 3
z = 4
assert(z == 4, "inline imposes no constraint")

<: "PASS: modifier keyword semantics"
