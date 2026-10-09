#!al
# AL_SLAB_TRAP=1 health guard: the mprotect page-trap mode quarantines freed
# slots and protects fully-freed pages read-only; a stale write into a trapped
# slot faults in the writer's context (the crash forensics name the writer's
# stack). This test drives heavy allocation/free churn + GC rounds under the
# trap and asserts a clean run - proving the trap's quarantine/release cycle
# does not corrupt the allocator itself and never false-busts on healthy
# traffic (protect-on-free + release-at-collect + refill-from-released all
# exercised).
#
# Runs via its .env: AL_SLAB_TRAP=1 + AL_GC_THRESHOLD=1 (maximum release
# cycles). A [SLABPOP]-class bust here is a trap false positive - a failure.

import time

mainCh = channel(8)
seen = 0

function Producer(n) {
    i = 0
    while i < n {
        mainCh.send({"seq": i, "pad": %"pad-{i}-abcdefghijklmnopqrstuvwxyz0123456789"})
        i += 1
    }
    return i
}

# churn worker: rapid alloc/free of mixed-size objects (bucket spread) while
# the trap quarantines and the GC rounds release pages back
function Churn(id, rounds) {
    r = 0
    while r < rounds {
        keep = []
        k = 0
        while k < 200 {
            keep.append({"id": id, "r": r, "k": k, "pad": %"churn-{id}-{r}-{k}-payload"})
            k += 1
        }
        # drop the batch (all freed -> pages trap -> GC releases them)
        keep = void
        r += 1
    }
    return id
}

co Producer(300)
workers = []
for w : range(4) {
    workers.append(co Churn(w, 40))
}

while seen < 300 {
    r = channelSelect([[mainCh, "recv"]], 200)
    if r[0] == -1 {
        continue
    }
    v = r[1]
    assert(v["pad"] == %"pad-{v["seq"]}-abcdefghijklmnopqrstuvwxyz0123456789", "payload corrupted: " + str(v))
    seen += 1
}

for w : workers {
    try {
        w.wait(30000)
    } catch e {
        assert(false, "churn worker faulted: " + type(e).name)
    }
}

assert(seen == 300, "expected 300 payloads, got " + str(seen))

<: "PASS test_gc_slab_trap_churn (seen=" + str(seen) + ")\n"
