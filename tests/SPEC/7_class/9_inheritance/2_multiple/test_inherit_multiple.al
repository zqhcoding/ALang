#!al
# multiple inheritance -- class C(A, B)
class A { a = 1 }
class B { b = 2 }
class C(A, B) { c = 3 }
c = C()
assert(c.a == 1 && c.b == 2 && c.c == 3)
<: "PASS: multiple inheritance\n"
