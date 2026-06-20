#!al
# §7.9.1: single inheritance — class B(A)
class A { x = 1 }
class B(A) { y = 2 }
b = B()
assert(b.x == 1 && b.y == 2)
<: "PASS: §7.9.1 single inheritance\n"
