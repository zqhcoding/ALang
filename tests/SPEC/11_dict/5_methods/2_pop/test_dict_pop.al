#!al

# SPEC 11.5.2: pop

d = {"a": 1}
v = d.pop("a")
assert(v == 1)
assert(d.len == 0)

d2 = {"x": 10, "y": 20}
v2 = d2.pop("x")
assert(v2 == 10)
assert(d2.len == 1)

# pop with default (key not found)
d3 = {"a": 1}
v3 = d3.pop("z", 99)
assert(v3 == 99)

# pop with default void
d4 = {"a": 1}
v4 = d4.pop("z", void)
assert(v4 == void)

<: "PASS: §11.5.2 pop\n"
