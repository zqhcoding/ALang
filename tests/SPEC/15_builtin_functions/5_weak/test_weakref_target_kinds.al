#!al
# weakref() target kinds
# weakref() accepts registry-attachable values: objects, strings, bytes,
# coroutine handles, iterators and callable values (functions, graphs, class
# values). Scalars and other slots without attachable storage are rejected.
# Weak-container weak sides accept the same kinds. A finished coroutine's
# frame releases at the scheduler's next drain, so the coro death assertion
# settles with a park plus churn first.

import time

function TargetFn() {
    return 1
}

c = co TargetFn()
wc = weakref(c)
assert(wc.get().result == 1, "weakref accepts a coroutine handle")
c = void
time.sleep(0.05)
k = 0
while k < 20000 {
    t = {"a": k}
    k += 1
}
assert(wc.get() == void, "coroutine handle weakref clears with the frame")

it = iter([1, 2])
wi = weakref(it)
assert(wi.get() != void, "weakref accepts an iterator")
it = void
assert(wi.get() == void, "iterator weakref clears with the iterator")

wv = WeakValueDict()
wv.put("k", "heap-value-1")
assert(wv.get("k") == "heap-value-1", "weak value dict accepts a heap string")

wf = weakref(TargetFn)
assert(wf.get()() == 1, "weakref accepts a function and the upgrade stays callable")

thrown = false
try {
    wbad = weakref(42)
} catch e {
    thrown = true
}
assert(thrown, "scalar targets raise TypeError")

print("PASS SPEC 15.5 weakref target kinds\n")
