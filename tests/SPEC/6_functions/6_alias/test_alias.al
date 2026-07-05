#!al
func F() { return 1 }
assert(F() == 1)
def G() { return 2 }
assert(G() == 2)
method H() { return 3 }
assert(H() == 3)
function K() { return 4 }
assert(K() == 4)
<: "PASS: §6.6 function alias keywords\n"
