#!al
function double(x) { return x * 2 }
function triple(x) { return x * 3 }
result = triple(double(5))
assert(result == 30)
<: "PASS: §6.3.3 chained call\n"
