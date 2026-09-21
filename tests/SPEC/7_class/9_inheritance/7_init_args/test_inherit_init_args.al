#!al
# SPEC 7.9: initialization notes for subclasses.
# Override priority: constructor args > subclass body initializer > parent
# initializer. An inherited attribute with no initializer anywhere must be
# provided at construction. Each attribute is assigned exactly once.
class Base {
    x = 1
    host
}
class Mid(Base) {
    x = 2
}

d = Mid(host="d")
assert(d.x == 2, "subclass body wins over parent")
assert(d.host == "d", "bare inherited attr provided at construction")

m = Mid(x=5, host="m")
assert(m.x == 5, "constructor arg wins")

class Plain(Base) {}
p = Plain(host="p")
assert(p.x == 1, "parent initializer applies without override")

<: "PASS: 7.9 subclass init args\n"
