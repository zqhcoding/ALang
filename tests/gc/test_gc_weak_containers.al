#!al
# Guard (weak-container contract): the four weak containers delegate their
# storage to an inner plain dict/set whose weak sides are WeakRef wrappers,
# so a dead weak side never pins anything and its entry vanishes at the
# next observation (len/get/has/iteration prune lazily). Identity lookups
# match by the referent object; scalars on a weak side are permanently
# strong (documented); iter() yields a live-entry snapshot. Assertions run
# immediately after the referent drop - the clearing is synchronous in the
# destroy path, exactly like the WeakRef guard.

class Node {
    tag = 0
}

# --- WeakValueDict: strong keys, weak values ---
d = WeakValueDict()
n1 = Node()
n1.tag = 1
d.put("a", n1)
assert(d.has("a"), "weakvaluedict has live entry")
got = d.get("a")
assert(got != void && got.tag == 1, "weakvaluedict resolves the live value")
got = void
n1 = void
assert(d.get("a") == void, "weakvaluedict value cleared at referent death")
assert(d.has("a") == false, "weakvaluedict has() false after value death")
assert(len(d) == 0, "weakvaluedict len prunes dead entries")
# scalar value: permanently strong (documented)
d.put("pi", 3)
assert(d.get("pi") == 3, "scalar value stored strongly")
assert(len(d) == 1, "scalar-valued entry stays")
d.remove("a")
d.remove("pi")
assert(len(d) == 0, "remove clears entries")

# --- WeakKeyDict: weak keys (identity), strong values ---
d = WeakKeyDict()
k1 = Node()
k1.tag = 10
d.put(k1, "v1")
assert(d.has(k1), "weakkeydict has live key")
assert(d.get(k1) == "v1", "weakkeydict resolves by identity")
k1 = void
assert(d.has(k1) == false, "dead key resolves false")
assert(len(d) == 0, "weakkeydict len prunes dead keys")
# scalar key: rejected (weak keys match by identity)
ok = true
try {
    d.put(5, "x")
    ok = false
} catch e {
    ok = true
}
assert(ok, "scalar weak key is a TypeError")

# --- WeakDict: both sides weak ---
d = WeakDict()
ka = Node()
ka.tag = 20
va = Node()
va.tag = 21
d.put(ka, va)
assert(d.has(ka), "weakdict has live pair")
got = d.get(ka)
assert(got != void && got.tag == 21, "weakdict resolves the live value")
got = void
va = void
assert(d.get(ka) == void, "weakdict value death clears the entry")
assert(len(d) == 0, "weakdict value-side prune works")
d.put(ka, "strong")
assert(d.get(ka) == "strong", "weakdict accepts a strong value")
ka = void
assert(len(d) == 0, "weakdict key-side prune works")

# --- WeakSet: weak elements ---
s = WeakSet()
e1 = Node()
e1.tag = 30
s.add(e1)
assert(s.has(e1), "weakset has live element")
assert(len(s) == 1, "weakset len counts live elements")
e1 = void
assert(s.has(e1) == false, "dead element resolves false")
assert(len(s) == 0, "weakset len prunes dead elements")
s.add(7)
assert(s.has(7), "scalar member stored strongly")
assert(len(s) == 1, "scalar member stays")

# --- iteration: live-entry snapshot ---
d = WeakKeyDict()
keepers = []
i = 0
while i < 5 {
    k = Node()
    k.tag = 100 + i
    d.put(k, i)
    keepers.append(k)
    i += 1
}
assert(len(d) == 5, "all entries live before the drop")
# drop every odd-tag key: the entry must vanish at the next observation
i = 0
while i < 5 {
    if i % 2 == 1 {
        keepers[i] = void
    }
    i += 1
}
assert(len(d) == 3, "len prunes the three dead keys")
seen = 0
for k : d {
    seen += 1
    assert(k.tag % 2 == 0, "snapshot yields only live keys")
}
assert(seen == 3, %"snapshot yields the three live keys, got {seen}")

# --- registry churn: wrappers die constantly with their containers ---
i = 0
while i < 3000 {
    w = WeakValueDict()
    t = Node()
    t.tag = i
    w.put("k", t)
    if w.get("k") == void {
        error "weak value resolved void while alive (iter " + str(i) + ")"
    }
    i += 1
}

print("PASS gc/weak-containers\n")
