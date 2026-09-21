#!al
# Regression: attribute override initialization semantics.
# 1. Only the last declaration of an attribute runs: an overridden parent
#    attribute must not construct the parent's default just to discard it.
# 2. A literal override of a non-literal parent initializer keeps the child
#    value (no stale parent segment clobbering).
# 3. Constructor args beat both bodies; named args bind overridden attrs
#    without shifting sibling attributes.

class Base {
    tag = "base"
    items = [1, 2, 3]
    count = 7
}

class Child(Base) {
    tag = "child"
    items = 42
    extra = "own"
}

d = Child()
assert(d.tag == "child", "child body wins")
assert(d.items == 42, "literal override of container parent attr")
assert(d.count == 7, "inherited sibling keeps parent default")
assert(d.extra == "own", "own attr default")

n = Child(tag="arg", count=9)
assert(n.tag == "arg", "named arg wins over child body")
assert(n.count == 9, "named arg on inherited attr")
assert(n.items == 42 && n.extra == "own", "named args do not shift siblings")

p = Child("pos")
assert(p.tag == "pos", "positional arg wins over child body")
assert(p.items == 42, "positional partial keeps child defaults")

<: "class override init OK\n"
