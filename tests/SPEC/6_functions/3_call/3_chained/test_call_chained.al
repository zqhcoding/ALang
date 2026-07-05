#!al
function Double(x) { return x * 2 }
function Triple(x) { return x * 3 }
result = Triple(Double(5))
assert(result == 30)
<: "PASS: §6.3.3 chained call\n"
