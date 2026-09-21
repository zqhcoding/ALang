#!al
# SPEC 7.2.2/7.2.3: initializer arguments can target inherited attributes.
# Positional binding order: inherited attributes first (parent declaration
# order), then the subclass's own attributes.
class Base {
    a = 1
    b = 2
}
class Child(Base) {
    c = 3
}

d = Child()
assert(d.a == 1 && d.b == 2 && d.c == 3)

n = Child(a=10, c=30)
assert(n.a == 10 && n.b == 2 && n.c == 30)

p = Child(20, 21, 22)
assert(p.a == 20 && p.b == 21 && p.c == 22)

q = Child(40)
assert(q.a == 40 && q.b == 2 && q.c == 3)

<: "PASS: 7.2 initializer on inherited attributes\n"
