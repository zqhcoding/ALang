#!al
# §7.9.3: MRO — leftmost parent wins
class A { function F() { return "A" } }
class B { function F() { return "B" } }
class C(A, B) { }
c = C()
assert(c.F() == "A")
<: "PASS: §7.9.3 MRO\n"
