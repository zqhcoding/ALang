#!al
# §7.7: objects as function parameters
class P { x = 0 }
function f(obj) { return obj.x }
assert(f(P(x=42)) == 42)
<: "PASS: §7.7 object as param\n"
