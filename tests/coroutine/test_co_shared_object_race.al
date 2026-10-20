#!al
# Shared-object attrs race guard: coros across M:N workers race the
# instance-attrs FlatHashMap and the dict-entries OrderedHashMap. Readers
# hammer attr reads (FlatHashMap::Find on every dispatch and LoadAttr);
# writers oscillate the attr/dict load across growth boundaries so
# MaybeGrow -> Rehash deallocates the old bucket/entry memory while
# concurrent Find still walks it (the unsynchronized map contract). Under
# ASan poison_history_size the report names the freeing stack. Passes only
# when the maps are memory-safe under this concurrency.

import time

class Cell {
    count = 0
    data = 0
    function touch(n) {
        self.data = n
        return self.data
    }
}

cell = Cell()
cell.cache = {}
cell.growth = {}

wg = waitGroup()
stop = false

readers = 3
writers = 3
rounds = 25

wg.add(readers + writers)

function makeReader(id) {
    return function() {
        extern cell
        extern wg
        extern stop
        extern rounds
        n = 0
        while !stop && n < rounds {
            # attrs Find on every access + method dispatch
            v = cell.data
            cell.touch(n)
            time.sleep(0)
            d = cell.cache
            if d != void {
                x = d.len
            }
            n += 1
        }
        wg.done()
    }
}

function makeWriter(id) {
    return function() {
        extern cell
        extern wg
        extern stop
        extern rounds
        n = 0
        while n < rounds {
            # oscillate the attr load across growth boundaries: every phase
            # crosses a MaybeGrow threshold, deallocating old bucket memory
            # while readers walk it
            k = 0
            while k < 12 {
                setattr(cell, %"a{id}-{n}-{k}", k)
                time.sleep(0)
                k += 1
            }
            k = 0
            while k < 12 {
                delattr(cell, %"a{id}-{n}-{k}")
                time.sleep(0)
                k += 1
            }
            # same oscillation on the instance dict entries (OrderedHashMap)
            k = 0
            while k < 12 {
                cell.cache[%"d{id}-{n}-{k}"] = k
                k += 1
            }
            k = 0
            while k < 12 {
                cell.cache.pop(%"d{id}-{n}-{k}")
                k += 1
            }
            n += 1
        }
        wg.done()
    }
}

# co runs the call itself in the new coroutine (SPEC 13.1): makeReader/
# makeWriter are closure factories, so call them first and spawn the
# returned closures - spawning `co makeReader(i)` would run the factory
# body in the coroutine, never reach wg.done(), and park wg.wait() forever.
print("spawning readers")
i = 0
while i < readers {
    reader = makeReader(i)
    co reader()
    print(%"spawned reader {i}")
    i += 1
}
print("spawning writers")
i = 0
while i < writers {
    writer = makeWriter(i)
    co writer()
    print(%"spawned writer {i}")
    i += 1
}

# main churns allocations to force GC rounds over the racing heap
i = 0
while i < 150 {
    junk = [%"churn-{i}", [i, i + 1]]
    time.sleep(0.002)
    i += 1
}

print("main churn done, setting stop")
stop = true
print("waiting")
wg.wait()
print("joined")

assert(cell.count == 0, "count intact")
assert(cell.data != void, "data slot intact")
assert(cell.cache.len == 0, "cache drained: " + str(cell.cache.len))
print("PASS shared-object attrs race: cell.data=" + str(cell.data))
