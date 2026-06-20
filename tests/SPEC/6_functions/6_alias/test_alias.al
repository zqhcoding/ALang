#!al
func f() { return 1 }
assert(f() == 1)
def g() { return 2 }
assert(g() == 2)
method h() { return 3 }
assert(h() == 3)
function k() { return 4 }
assert(k() == 4)
<: "PASS: §6.6 function alias keywords\n"
