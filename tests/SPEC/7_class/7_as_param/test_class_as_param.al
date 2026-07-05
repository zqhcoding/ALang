#!al
# §7.7: objects as function parameters
class P { x = 0 }
function F(obj) { return obj.x }
assert(F(P(x=42)) == 42)
<: "PASS: §7.7 object as param\n"
