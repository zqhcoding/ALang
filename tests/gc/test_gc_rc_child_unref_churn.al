# Regression (rc destroy path): GcCollector::UnrefChildSlots only released
# string/bytes children; object/iterator children of destroyed parents kept
# their refcount pinned forever, so the sweep killed them (unmarked + rc>0)
# while surviving holders still referenced them - the stale-GcRef/double-free
# family downstream. The churn crosses a GC round on every destroy
# (AL_GC_THRESHOLD=1 via the .env), so each parent teardown races the
# collector; survivors must read back intact afterwards.

function mkParent(i) {
    return {"idx": i, "data": [i, i + 1], "child": {"v": i, "tag": "t" + str(i % 3)}}
}

keep = []
i = 0
while i < 2000 {
    p = mkParent(i)
    if i % 7 == 0 {
        keep.append(p)
    }
    i = i + 1
}
assert(len(keep) == 286, "kept count: " + str(len(keep)))

# Shared object child referenced from many short-lived parents plus survivors:
# every destroy must release exactly its own reference.
shared = {"v": 42}
alive = []
i = 0
while i < 1500 {
    p = {"shared": shared, "n": i}
    if i % 11 == 0 {
        alive.append(p)
    }
    i = i + 1
}

# Survivor integrity after the churn: no double-destroy, no freed-child reads.
i = 0
while i < len(keep) {
    p = keep[i]
    assert(p["idx"] == i * 7, "idx mismatch at " + str(i))
    assert(p["data"][1] == i * 7 + 1, "data mismatch at " + str(i))
    assert(p["child"]["v"] == i * 7, "child mismatch at " + str(i))
    assert(p["child"]["tag"] == "t" + str((i * 7) % 3), "tag mismatch at " + str(i))
    i = i + 1
}
i = 0
while i < len(alive) {
    assert(alive[i]["shared"]["v"] == 42, "shared child corrupted at " + str(i))
    assert(alive[i]["n"] == i * 11, "alive slot corrupted at " + str(i))
    i = i + 1
}
assert(shared["v"] == 42, "shared object corrupted after churn")

<: "PASS test_gc_rc_child_unref_churn"
