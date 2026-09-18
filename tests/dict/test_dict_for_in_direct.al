#!al
# RED guard: direct for-in over a dict.
# SPEC 10.4: keys()/values()/items() and "for k : d" all yield keys in
# first-insertion order - `for k : d` must iterate keys like iter(d) already
# does.

d = {"a": 1, "b": 2, "c": 3}
acc = ""
for k : d {
    acc += k
}
assert(acc == "abc", "for k : d must iterate keys in insertion order, got " + acc)

# Mutation during iteration is not exercised here; ordering only.
d2 = {}
d2["x"] = 10
d2["y"] = 20
total = 0
for k : d2 {
    total += d2[k]
}
assert(total == 30)

<: "dict-for-in-direct OK"
