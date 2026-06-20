#!al
# §7.8: returning objects from functions
class P { x = 0 }
function makeP(v) { return P(x=v) }
p = makeP(99)
assert(p.x == 99)
<: "PASS: §7.8 object as return\n"
