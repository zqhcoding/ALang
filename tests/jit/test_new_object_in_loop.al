#!al
# JIT: Inst_NewObject in a hot loop. NewObject is in the traceable
# instruction whitelist (vm.cc IsJitTraceableLoop). Verifies the JIT
# path correctly constructs fresh class instances each iteration and
# that the GC sees/reclaims them.

class Point {
    x = 0
    y = 0
    function GetX() { return x }
}
n = 2000 : int
sum = 0 : int
i = 0 : int
while i < n {
    p = Point()
    p.x = i
    sum = sum + p.GetX()
    i = i + 1
}
assert(sum == n * (n - 1) / 2)
assert(sum == 1999000)
<: sum