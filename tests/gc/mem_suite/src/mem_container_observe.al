#!al
# RC/GC: trackable-container observer payloads reclaim cleanly. The observer
# closures are GC children of the container (traced via ForEachGcChild), so a
# tracked container with an observing closure chain that ends up
# unreachable must be reclaimed by a full round, and a reference cycle
# through an observer's container must not pin the closure.
AL_GC_THRESHOLD = 5000

# Phase 1: churn tracked containers with observing closures; drop everything
# each round. A leak would keep the closures (and their captures) alive.
i = 0
while i < 2000 {
    events = []
    d = {"k": i}
    d.observeWrite(function(c, op, key, nv) {
        events.append(op)
    })
    d["k"] = i + 1
    d = void
    events = void
    i = i + 1
}

# Phase 2: a cycle through the observer's captured container: the container
# is observed by a closure that captures the container itself. The whole
# island must still be reclaimable (the observer slots are GC edges).
j = 0
while j < 500 {
    cyc = {"self": void}
    cyc.observeWrite(function(c, op, key, nv) {
        void
    })
    cyc["self"] = cyc
    cyc = void
    j = j + 1
}

# Phase 3: the write event's oldValue holds the replaced value across the
# callback; churn overwrites that keep the old object alive only for the
# callback's duration must not leak it afterwards.
k = 0
while k < 2000 {
    scratch = []
    holder = {"payload": {"n": k}}
    holder.observeWrite(function(c, op, key, nv, old) {
        scratch.append(old["n"])
    })
    holder["payload"] = {"n": k + 1}
    holder["payload"] = {"n": k + 2}
    holder = void
    scratch = void
    k = k + 1
}

<: "done\n"
