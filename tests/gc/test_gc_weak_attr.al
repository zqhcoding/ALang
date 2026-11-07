#!al
# Guard (weak attribute contract): a `weak` class attribute stores a holder
# that keeps no refcount unit on the value, so the value's lifetime is owned
# entirely by the strong references elsewhere. Reads unwrap the holder back
# to the value (void once it is gone), writes wrap heap values into holders,
# and identity-free scalars round-trip unchanged. The holder wrap/unwrap runs
# on every attribute path - the name-keyed module-level loads/stores, the
# flat-index imm paths, the fused method-call paths (self.attr reads, returns
# and stores), and the constructor's positional attribute fill.

class Target {
    tag = 0
}

class Holder {
    weak target
    n = 0
}

class Derived(Holder) {
    extra = 1
}

# 1. Alive read unwraps to the referent itself (name-keyed module path).
t = Target()
t.tag = 7
h = Holder()
h.target = t
got = h.target
assert(got != void, "alive weak attr resolves")
assert(got.tag == 7, "unwrapped referent carries its state")
got = void

# 2. Death clears synchronously on the last unref.
t = void
assert(h.target == void, "weak attr reads void after the referent dies")

# 3. Identity-free values round-trip unchanged (no holder, no wrap).
h.n = 5
assert(h.n == 5, "int round-trips through a weak-slot class")
h.n = 2.5
assert(h.n == 2.5, "float round-trips")
h.n = true
assert(h.n == true, "bool round-trips")
h.target = "anchor"
assert(h.target == "anchor", "interned string round-trips (immortal referent)")
hs = "heap-" + str(4321)
h.target = hs
assert(h.target == "heap-4321", "heap string resolves while alive")
hs = void
h.target = void
assert(h.target == void, "explicit void store reads void")

# 4. The weak attribute does not keep its value alive: a target reachable
# only through the attr dies, and the attr reads void from then on.
h2 = Holder()
solitary = Target()
solitary.tag = 11
h2.target = solitary
assert(h2.target.tag == 11, "pre-death read works")
solitary = void
assert(h2.target == void, "weak attr did not keep the solitary target alive")

# 5. Method paths: the fused self.attr read, store and return forms wrap and
# unwrap exactly like the module-level dotted forms.
class Methods {
    weak target

    function Store(v) {
        self.target = v
    }

    function Read() {
        return self.target
    }

    function ReadTag() {
        x = self.target
        if x == void {
            return -1
        }
        return x.tag
    }
}

m = Methods()
mt = Target()
mt.tag = 21
m.Store(mt)
assert(m.ReadTag() == 21, "fused self.attr store + read unwrap")
got = m.Read()
assert(got != void, "fused return unwraps the holder")
got = void
mt = void
assert(m.Read() == void, "fused return reads void after referent death")
assert(m.ReadTag() == -1, "fused self.attr read of a dead holder is void")

# 6. Inheritance: the weak modifier rides the attribute into the derived
# layout - stores on derived instances wrap, deaths clear, base instances
# keep their own holders.
d = Derived()
dt = Target()
dt.tag = 31
d.target = dt
assert(d.target.tag == 31, "derived instance unwraps the inherited weak attr")
dt = void
assert(d.target == void, "derived weak attr clears at referent death")
db = Derived()
bt = Target()
bt.tag = 32
db.target = bt
bt = void
assert(db.target == void, "second derived instance clears independently")

# 7. Constructor positional fill: a value that lands on a weak slot is
# wrapped; a missing weak slot starts void.
ct = Target()
ct.tag = 41
hc = Holder(ct)
assert(hc.target.tag == 41, "constructor arg on a weak slot unwraps")
ct = void
assert(hc.target == void, "constructor-wrapped weak slot clears at death")
he = Holder()
assert(he.target == void, "weak slot without a constructor arg starts void")

# 8. Rebinding swaps the referent: the old target dies when the store
# replaces it (the holder holds no unit, the strong side was already gone).
r1 = Target()
r1.tag = 51
hr = Holder()
hr.target = r1
r1 = void
assert(hr.target == void, "first referent died before the rebind")
r2 = Target()
r2.tag = 52
hr.target = r2
assert(hr.target.tag == 52, "rebind resolves to the new referent")
r2 = void
assert(hr.target == void, "rebind target death clears the attr")

# 9. Churn: repeated wrap/unwrap cycles through every path must stay
# consistent and never retain the targets.
i = 0
while i < 5000 {
    obj = Target()
    obj.tag = i
    hh = Holder()
    hh.target = obj
    if hh.target.tag != i {
        error "weak attr churn mismatch (iter " + str(i) + ")"
    }
    if hh.n != 0 {
        error "non-weak attr corrupted during churn (iter " + str(i) + ")"
    }
    obj = void
    if hh.target != void {
        error "weak attr retained its target (iter " + str(i) + ")"
    }
    i += 1
}

print("PASS gc/weak-attr\n")
