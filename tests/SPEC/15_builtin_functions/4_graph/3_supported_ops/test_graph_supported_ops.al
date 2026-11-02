#!al
# SPEC 15.4.3: supported graph ops (compile-time check)
graph test_square(x) { return ops.square(x) }
graph test_neg(x) { return ops.neg(x) }
graph test_add(x, y) { return ops.add(x, y) }
graph test_sub(x, y) { return ops.sub(x, y) }
graph test_mul(x, y) { return ops.mul(x, y) }
graph test_div(x, y) { return ops.div(x, y) }

# Verify parsing and compilation only
<: "PASS: §15.4.3 graph supported ops\n"
