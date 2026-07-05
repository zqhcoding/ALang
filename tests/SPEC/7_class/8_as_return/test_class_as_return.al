#!al
# §7.8: returning objects from functions
class P { x = 0 }
function MakeP(v) { return P(x=v) }
p = MakeP(99)
assert(p.x == 99)
<: "PASS: §7.8 object as return\n"
