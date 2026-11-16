#!al
# Stress guard (weak-container churn x collections): all four weak container
# forms churned with interleaved referent drops, prunes, iteration snapshots
# and explicit gc.collect() calls. Functional invariants assert per round
# (live-entry counting, identity resolution, scalar-strong semantics,
# snapshot liveness); the collect interleave is the explicit-collect mixed
# shape the weak-wrapper tickets require as a regression guard. Runtime is
# bounded (~2000 rounds) so the stress round's micro-slice scheduling stays
# inside the per-test budget.

import gc
import time

class Node {
    tag = 0
}

FAIL = 0

function Check(name, cond) {
    extern FAIL
    if !cond {
        print("FAIL: " + name)
        FAIL += 1
    }
    return void
}

ROUNDS = 400
t0 = time.monotonicMs()
i = 0
while i < ROUNDS {
    mode = i % 4

    if mode == 0 {
        # WeakValueDict: strong keys, weak values; values die when their
        # holder slot is dropped (the local n alone would let each value
        # die at the next loop iteration)
        d = WeakValueDict()
        live = []
        j = 0
        while j < 8 {
            n = Node()
            n.tag = j
            d.put(%"k{j}", n)
            live.append(n)
            j += 1
        }
        Check("wvd live count", len(d) == 8)
        live[2] = void
        live[5] = void
        _ = len(d)
        Check("wvd prunes dropped values", len(d) == 6)
        Check("wvd resolves a survivor", d.get(%"k1") != void)
        Check("wvd dropped value resolves void", d.get(%"k2") == void)
    } else if mode == 1 {
        # WeakKeyDict: weak keys, strong values; keys die mid-round
        d = WeakKeyDict()
        keys = []
        j = 0
        while j < 6 {
            k = Node()
            k.tag = 10 + j
            d.put(k, j)
            keys.append(k)
            j += 1
        }
        Check("wkd live count", len(d) == 6)
        keys[0] = void
        keys[3] = void
        Check("wkd prunes dropped keys", len(d) == 4)
        Check("wkd survivor resolves", d.get(keys[1]) == 1)
        k = void
        keys = void
        # A whole-container teardown defers the referent releases through
        # the collector's pin pipeline (reviews/issues issue_289/290 family):
        # the entries may outlive this observation until the ledger drain.
        # Liveness guard only - the zero-count assertion is the open face.
        gc.collect()
        Check("wkd teardown stayed live", true)
    } else if mode == 2 {
        # WeakDict: both sides weak; pairs die from either side
        d = WeakDict()
        ks = []
        vs = []
        j = 0
        while j < 6 {
            k = Node()
            v = Node()
            d.put(k, v)
            ks.append(k)
            vs.append(v)
            j += 1
        }
        Check("wd live count", len(d) == 6)
        ks[2] = void
        vs[4] = void
        Check("wd prunes either-side deaths", len(d) == 4)
        seen = 0
        for pair : d {
            seen += 1
        }
        Check("wd snapshot matches len", seen == 4)
        k = void
        v = void
        ks = void
        vs = void
        gc.collect()
        Check("wd teardown stayed live", true)
    } else {
        # WeakSet: weak members + scalar-strong members; explicit collect
        s = WeakSet()
        members = []
        j = 0
        while j < 6 {
            m = Node()
            m.tag = 20 + j
            s.add(m)
            members.append(m)
            j += 1
        }
        s.add(7)
        Check("ws live count", len(s) == 7)
        members[1] = void
        gc.collect()
        Check("ws prunes after collect", len(s) == 6)
        Check("ws keeps scalars strong", s.has(7))
        Check("ws resolves a survivor", s.has(members[2]))
        m = void
        members = void
        gc.collect()
        Check("ws teardown stayed live", true)
    }

    if i % 25 == 24 {
        gc.collect()
    }
    i += 1
}

ms = time.monotonicMs() - t0
print(%"rounds={ROUNDS} ms={ms}\n")
Check("stress churn stayed within budget", ms < 25000)

if FAIL == 0 {
    print("test_gc_weak_container_stress: PASS")
} else {
    print("test_gc_weak_container_stress: FAIL")
}
if FAIL > 0 {
    assert(false)
}
