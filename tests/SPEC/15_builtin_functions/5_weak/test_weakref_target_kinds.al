#!al
# weakref() target kinds
# weakref() accepts GcHeader-managed heap values: objects, strings, bytes,
# coroutine handles and iterators. Functions are rejected: their storage is
# not GcHeader-managed (a separate requirement ticket tracks their weak
# form). Weak-container weak sides accept the same five heap kinds.

function TargetFn() {
    return 1
}

c = co TargetFn()
wc = weakref(c)
assert(wc.get().result == 1, "weakref accepts a coroutine handle")
c = void
assert(wc.get() == void, "coroutine handle weakref clears with the frame")

it = iter([1, 2])
wi = weakref(it)
assert(wi.get() != void, "weakref accepts an iterator")
it = void
assert(wi.get() == void, "iterator weakref clears with the iterator")

wv = WeakValueDict()
wv.put("k", "heap-value-1")
assert(wv.get("k") == "heap-value-1", "weak value dict accepts a heap string")

thrown = false
try {
    wf = weakref(TargetFn)
} catch e {
    thrown = true
}
assert(thrown, "function targets raise TypeError")

print("PASS SPEC 15.5 weakref target kinds\n")
