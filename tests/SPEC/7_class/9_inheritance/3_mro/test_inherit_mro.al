#!al
# §7.9.3: MRO — leftmost parent wins
class A { function f() { return "A" } }
class B { function f() { return "B" } }
class C(A, B) { }
c = C()
assert(c.f() == "A")
<: "PASS: §7.9.3 MRO\n"
