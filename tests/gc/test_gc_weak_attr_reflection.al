#!al
# Guard (weak attribute reflection symmetry): the reflection readers resolve
# a weak attribute to its TARGET, matching the dot-read path. A dead target
# reads void everywhere, and a vars() snapshot keeps its resolved values
# alive like any other container copy. The death assertions churn a round
# first: a construction- or read-path transient unit can delay the payload's
# destroy to the next round (the known dangling return-path unit family),
# and the weak clear lands with that destroy.

class Payload {
    tag = 0
}

class Holder {
    weak t
}

h = Holder()
p = Payload()
p.tag = 7
h.t = p

# 1. getattr resolves the target while it is alive.
g = getattr(h, "t")
assert(g.tag == 7, "getattr resolves the weak attribute to the target")
g = void

# 2. vars() snapshots resolved targets; the snapshot copy keeps them alive.
d = vars(h)
assert(d["t"].tag == 7, "vars resolves the weak attribute to the target")

# 3. Dropping the strong reference is not enough while the snapshot holds a
# resolved copy: the payload stays alive through it.
p = void
assert(d["t"].tag == 7, "the vars snapshot kept its resolved copy alive")

# 4. Once the snapshot copy is dropped too, the payload dies and every
# reader resolves void (after the transient-unit delay drains).
d = void
k = 0
while k < 50000 {
    t = {"a": k}
    k += 1
}
assert(getattr(h, "t") == void, "getattr returns void for a dead target")
d2 = vars(h)
assert(d2["t"] == void, "vars returns void for a dead target")

# 5. The dot-read path is unchanged and stays the primary contract.
p2 = Payload()
p2.tag = 9
h.t = p2
assert(h.t.tag == 9, "dot read resolves the weak attribute")
p2 = void
k = 0
while k < 50000 {
    t = {"a": k}
    k += 1
}
assert(h.t == void, "dot read returns void for a dead target")

print("PASS gc/weak-attr-reflection\n")
