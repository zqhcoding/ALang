#!al
# Refcount balance invariant (the lost-reference family): run a churn
# workload as a CHILD process with AL_REF_BALANCE_REPORT=1, then assert the
# child's report is empty. Every hot node (>= 100 ref ops) whose ref and
# unref counts diverge carries a lost reference - the exact "one missing
# +1" signature behind the premature-free crashes.
#
# Parent mode (default): spawn the child (this file re-invoked with
# AL_REFBAL_CHILD=1 via os.popen), capture the output, assert PASS and
# zero [REFBALANCE] imbalance rows.
# Child mode (AL_REFBAL_CHILD=1): run the churn workload only. All churn
# objects live in a function scope so nothing is held at exit; the report
# at exit must show every hot node balanced.

import os
import sys

childMode = os.getEnv("AL_REFBAL_CHILD", "") == "1"

function Churn(rounds) {
    # Everything in function scope: channel storm + map/filter callbacks +
    # closures + big-string address churn, mirroring the field pipeline.
    bus = channel(4)
    done = channel(8)

    function Worker(id, n) {
        # Per-worker local counter only: a shared dict incremented from
        # several workers loses updates (read-modify-write races).
        i = 0
        dbl = function (x) {
            return x * 2
        }
        while i < n {
            evs = [{"k": i, "t": %"-{id}-{i}"}]
            for ev : evs {
                bus.send(ev)
            }
            doubled = [1, 2, 3, 4].map(dbl)
            filtered = [1, 2, 3, 4, 5, 6].filter(function (x) {
                return x % 2 == 0
            })
            assert(doubled.len == 4 && filtered.len == 3, "map/filter must stay correct")
            # Shared-node churn (the rc_churn_soak shape): attribute + subscript
            # stores on the same dicts from every worker.
            widget = layers[i % 4]["widgets"][id % 6]
            widget["hits"] += 1
            widget["extra"] = %"/x-{id}-{i}"
            layers[(i + 1) % 4]["dirty"] = i
            i += 1
        }
        done.send(id)
        return n
    }

    padBase = ""
    k = 0
    while k < 256 {
        padBase = padBase + "x"
        k += 1
    }

    # Shared hot state: every worker mutates the SAME dicts every round, so
    # each widget node accumulates 6 * rounds ref ops - the hot nodes the
    # balance report needs (>= 100 ops each).
    layers = []
    li = 0
    while li < 4 {
        widgets = []
        wi2 = 0
        while wi2 < 6 {
            widgets.append({"id": li * 100 + wi2, "hits": 0, "extra": void})
            wi2 += 1
        }
        layers.append({"name": %"/layer-{li}", "widgets": widgets, "dirty": 0})
        li += 1
    }

    function Churner(rounds2) {
        i = 0
        while i < rounds2 {
            blobs = []
            j = 0
            while j < 12 {
                s = %"pad-{i}-{j}-" + padBase
                blobs.append({"k": s, "v": [s, s]})
                j += 1
            }
            assert(blobs.len == 12, "churn container must hold all entries")
            i += 1
        }
        return rounds2
    }

    workers = []
    wi = 0
    while wi < 6 {
        workers.append(co Worker(wi, rounds))
        wi += 1
    }
    churner = co Churner(rounds * 2)

    consumed = 0
    total = 6 * rounds
    finished = 0
    while finished < 6 {
        r = channelSelect([[bus, "recv"], [done, "recv"]], 5)
        if r[0] == 0 {
            consumed += 1
        } else if r[0] == 1 {
            finished += 1
        }
    }
    for w : workers {
        w.wait(120000)
    }
    churner.wait(120000)

    assert(consumed == total, %"main must consume all {total} events, got {consumed}")
    # Consistency: every shared widget took exactly its share of hits.
    totalHits = 0
    for layer : layers {
        for w2 : layer["widgets"] {
            totalHits += w2["hits"]
            if w2["extra"] != void && w2["extra"][0] != '/' {
                assert(false, "widget extra corrupted")
            }
        }
    }
    assert(totalHits == 6 * rounds, %"shared widgets must take {6 * rounds} hits, got {totalHits}")
    # Drop the last references before exit so the report sees only churn.
    bus = void
    done = void
    workers = void
    layers = void
    return consumed
}

if childMode {
    # No exit() here: the balance report runs after vm.Run() returns in
    # main.cc, and exit() would skip it.
    n = Churn(60)
    os.setEnv("AL_REFBAL_CONSUMED", str(n))
    <: "PASS gc/refbalance churn"
} else {
    # Parent mode: run the child with the report flag on. The parent's own
    # watchdog is off: the only thing it does is wait on the child, and the
    # quiescent-pump check would otherwise abort a healthy wait.
    os.setEnv("AL_VM_WATCHDOG", "off")
    os.setEnv("AL_REF_BALANCE_REPORT", "1")
    os.setEnv("AL_REFBAL_CHILD", "1")
    os.setEnv("AL_GC_THRESHOLD", "1")
    cmd = %"{sys.executable} {sys.argv[0]} 2>&1"
    text = os.popen(cmd, "r")
    assert(text.contains("PASS gc/refbalance churn"), %"child did not pass:\n{text}")

    refbal = []
    for ln : text.split("\n") {
        # The report's "image slide" banner (macOS symbolization hint, stderr)
        # and the trailing "summary" row are diagnostic metadata, not
        # imbalance rows - count only per-node rows. [REFBALANCE-NOTE] rows
        # are the printer's teardown-bookkeeping notes (small positive
        # residuals on long-lived VM objects, documented at the print site as
        # notes rather than findings) - counting them would judge the exit
        # bookkeeping, not the churn family this test hunts.
        if ln.contains("[REFBALANCE]") && !ln.contains("-NOTE") && !ln.contains("summary") && !ln.contains("image slide") {
            refbal.append(ln)
        }
    }
    for ln : refbal {
        <: ln + "\n"
    }
    assert(refbal.len == 0, %"refcount imbalance rows: {refbal.len} (see above)")

    <: "PASS gc/refbalance churn"
}

