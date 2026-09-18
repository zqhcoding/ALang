#!al
# Set operation battery (SPEC 11). {} is a dict, not a set (11.1); set
# comparison is object identity, so value checks use len/contains/toList.
# join/toString order is hash-dependent and only loosely pinned.

s = set(3, 1, 2, 1, 3)
assert(s.len == 3, "set() dedupes")
assert(s.contains(1) && s.has(3) && !s.contains(9))

# literal set dedupes too; heterogeneous values stay independent (11.1)
h = {1, "1", true}
assert(h.len == 3)

# add / remove return self (chainable)
a = {1}
assert(a.add(2).add(3).len == 3)
assert(a.remove(3).len == 2)
r = a.remove(99)
assert(r.len == 2, "remove of missing element keeps set")

# pop removes an arbitrary element (order unspecified)
p = {1, 2, 3}
before = p.len
p.pop()
assert(p.len == before - 1)

# copy is independent
c = {1, 2}
d = c.copy()
d.add(3)
assert(c.len == 2 && d.len == 3)

# union / intersection / difference return NEW sets (SPEC 11.3)
x = {1, 2, 3}
y = {3, 4}
u = x.union(y)
assert(u.len == 4, "union {1,2,3,4}")
assert(x.len == 3 && y.len == 2, "operands unchanged")
assert(id(u) != id(x) && id(u) != id(y), "union must build a new set")

i = x.intersection(y)
assert(i.len == 1 && i.contains(3))
assert(id(i) != id(x))

df = x.difference(y)
assert(df.len == 2 && df.contains(1) && df.contains(2))
assert(id(df) != id(x))

# map / filter return sets
function Double(v) {
    return v * 2
}
function IsBig(v) {
    return v >= 3
}
m = {1, 2}.map(Double)
assert(m.len == 2 && m.contains(2) && m.contains(4))
fl = {1, 2, 3}.filter(IsBig)
assert(fl.len == 1 && fl.contains(3))

# toList gives a list with matching size
tl = x.toList()
assert(tl.len == 3)

# join / toString produce non-empty strings
assert(x.join(",").len > 0)
assert(x.toString().len > 0)

# {} is a dict (SPEC 11.1), set() builds the empty set
assert(type({}).name == "dict")
empty = set()
assert(empty.len == 0 && empty.empty())

<: "set-ops-battery OK"
