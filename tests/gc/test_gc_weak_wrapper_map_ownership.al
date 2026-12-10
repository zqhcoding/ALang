#!al
# Guard (weak-container wrapper-map ownership): the regression sequence for
# the wrapperFor raw-borrow use-after-free. The identity-reuse map held raw
# pointers while the prune released inner-container entries - the prune's
# dead-key vector freed the wrapper at its scope end and the map cleanup
# then dereferenced the freed header. The fix makes the map own one unit
# per wrapper; this file pins the exact ordering that used to crash:
# put -> has -> get -> referent drop -> prune, double prunes, remove-then-
# prune, stale-map replacement after referent death, and cross-container
# identity reuse of one target.

import gc

class Node {
    tag = 0
}

FAIL = 0

function Check(name, cond) {
    extern FAIL
    if !cond {
        print("FAIL: " + name)
        FAIL += 1
    } else {
        print("ok: " + name)
    }
    return void
}

# --- 1) the original crash ladder: put/has/get/drop/len on WeakKeyDict ----
d = WeakKeyDict()
k1 = Node()
k1.tag = 10
d.put(k1, "v1")
Check("len counts the live entry", len(d) == 1)
Check("has resolves the live identity", d.has(k1))
Check("get resolves by identity", d.get(k1) == "v1")
k1 = void
Check("dead key has() false", d.has(Node()) == false)
Check("len prunes the dead key", len(d) == 0)
# double prune: a second observation must stay clean after the first release
Check("second prune stays clean", len(d) == 0)

# --- 2) remove() then prune: the user-remove map-staleness face ----------
d = WeakKeyDict()
k2 = Node()
k2.tag = 20
d.put(k2, "v2")
Check("remove returns cleanly", d.remove(k2) != void)
Check("len is empty after remove", len(d) == 0)
k2 = void
Check("prune after remove+drop stays clean", len(d) == 0)

# --- 3) cross-container identity reuse of one target ----------------------
shared = Node()
shared.tag = 30
da = WeakKeyDict()
db = WeakKeyDict()
da.put(shared, "a")
db.put(shared, "b")
Check("both containers hold the shared key", len(da) == 1 && len(db) == 1)
Check("container a resolves its value", da.get(shared) == "a")
Check("container b resolves its value", db.get(shared) == "b")
# drop one container: the other's wrapper must stay valid
da = void
gc.collect()
Check("surviving container unaffected", len(db) == 1)
Check("surviving container resolves", db.get(shared) == "b")
db = void
gc.collect()
print("checkpoint: cross-container reuse survived collections\n")

# --- 4) stale-map replacement: referent death, address stays mapped ------
d = WeakKeyDict()
kold = Node()
kold.tag = 40
d.put(kold, "old")
kold = void
Check("old entry pruned", len(d) == 0)
# a new object at a recycled address must not resurrect the stale wrapper
knew = Node()
knew.tag = 41
d.put(knew, "new")
Check("fresh identity resolves", d.get(knew) == "new")
knew = void
Check("fresh identity pruned", len(d) == 0)

# --- 5) WeakDict both-weak + iteration snapshot under churn --------------
d = WeakDict()
keys = []
vals = []
i = 0
k = void
v = void
while i < 20 {
    k = Node()
    k.tag = 100 + i
    v = Node()
    d.put(k, v)
    keys.append(k)
    vals.append(v)
    i += 1
}
Check("all pairs live", len(d) == 20)
# drop every even-tag key (values stay held): entries vanish at the next
# observation because the weak KEY side died
i = 0
while i < 20 {
    if i % 2 == 0 {
        keys[i] = void
    }
    i += 1
}
Check("prune removes the dropped half", len(d) == 10)
seen = 0
alive = 0
for k : d {
    seen += 1
    if k.tag % 2 == 1 {
        alive += 1
    }
}
Check("snapshot yields only live keys", seen == 10)
Check("snapshot yields the odd-tag half", alive == 10)
# now drop the remaining values: the weak VALUE side dies too. The loop's
# trailing local k/v still hold the last pair - void them as well, then the
# whole container must prune to empty.
i = 0
while i < 20 {
    vals[i] = void
    i += 1
}
Check("only the trailing-local pair survives", len(d) == 1)
k = void
v = void
Check("value-side death prunes the rest", len(d) == 0)

# --- 6) explicit collect interleaved with weak churn ---------------------
i = 0
while i < 50 {
    dk = WeakKeyDict()
    dv = WeakValueDict()
    t = Node()
    t.tag = 500 + i
    dk.put(t, i)
    dv.put("k", t)
    if dv.get("k") == void {
        error "weak value resolved void while alive (iter " + str(i) + ")"
    }
    _ = len(dk)
    if i % 7 == 0 {
        gc.collect()
    }
    if dv.get("k") == void {
        error "weak value lost after collect while alive (iter " + str(i) + ")"
    }
    i += 1
}
gc.collect()
print("checkpoint: collect-interleaved churn survived\n")

if FAIL == 0 {
    print("test_gc_weak_wrapper_map_ownership: PASS")
} else {
    print("test_gc_weak_wrapper_map_ownership: FAIL")
}
if FAIL > 0 {
    assert(false)
}
