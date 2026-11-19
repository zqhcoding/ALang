#!al
# MRO -- leftmost parent wins
class A { function F() { return "A" } }
class B { function F() { return "B" } }
class C(A, B) { }
c = C()
assert(c.F() == "A")
<: "PASS: MRO\n"
