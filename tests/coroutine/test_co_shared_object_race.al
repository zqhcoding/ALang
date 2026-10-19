#!al
# Shared-object attrs race guard: N coros across M:N workers hammer ONE
# shared object - half dispatch methods (attrs Find on every call), half
# write fresh attributes (Insert -> MaybeGrow -> Rehash, deallocating old
# bucket memory while concurrent Find still walks it). The FlatHashMap is
# unsynchronized, so the Find-vs-Rehash pair is a use-after-deallocate:
# ASan (poison_history_size) reports the freeing stack directly. Passes
# only when the attrs map is memory-safe under this concurrency.

import time

shared = {}
shared["bootstrap"] = 1

wg = waitGroup()
stop = false

readers = 4
writers = 3
rounds = 400

wg.add(readers + writers)

function makeReader(id) {
    return function() {
        extern shared
        extern wg
        extern stop
        n = 0
        while !stop && n < rounds {
            # method dispatch on the shared object: attrs Find on every call
            v = shared.get("bootstrap")
            s = shared.len
            n += 1
        }
        wg.done()
    }
}

function makeWriter(id) {
    return function() {
        extern shared
        extern wg
        extern stop
        n = 0
        while !stop && n < rounds {
            # Insert -> MaybeGrow -> Rehash: old bucket memory deallocated
            # while readers walk it (the unsynchronized FlatHashMap contract)
            shared[%"k{id}-{n}"] = n
            shared.pop(%"k{id}-{n}")
            n += 1
        }
        wg.done()
    }
}

i = 0
while i < readers {
    co makeReader(i)
    i += 1
}
i = 0
while i < writers {
    co makeWriter(i)
    i += 1
}
print("spawned")

# main churns to force GC rounds over the racing heap
i = 0
while i < 200 {
    junk = [%"churn-{i}", [i, i + 1]]
    time.sleep(0.002)
    i += 1
}

stop = true
print("churn done, waiting")
wg.wait()
print("joined")

assert(shared["bootstrap"] == 1, "bootstrap attr intact")
print("PASS shared-object attrs race: keys=" + str(shared.len))
