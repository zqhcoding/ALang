#!al
# objects as function parameters
class P { x = 0 }
function F(obj) { return obj.x }
assert(F(P(x=42)) == 42)
<: "PASS: object as param\n"
