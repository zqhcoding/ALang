#!al
# Guard (weak-form slot-kind admission): coroutine handles and iterators are
# GcHeader-managed heap values, so all three weak forms accept them, and heap
# strings work on the weak sides of the weak containers. Death clearing is
# synchronous with the referent's destroy path, like every other weak
# target; a finished coroutine's frame releases at the scheduler's next
# drain, so the coro death assertions settle with a park plus churn first.
# Functions stay rejected: their storage is not GcHeader-managed, and they
# are the one remaining cycle-capable kind without a weak form (tracked on
# its own ticket).

import time

function Seven() {
    return 7
}

# 1. weakref() over a coroutine handle resolves while the handle is held.
c = co Seven()
assert(c.result == 7, "completed coroutine reports its result")
wc = weakref(c)
assert(wc.get().result == 7, "weakref to a coroutine handle resolves the handle")
c = void
time.sleep(0.05)
k = 0
while k < 20000 {
    t = {"a": k}
    k += 1
}
assert(wc.get() == void, "coroutine handle weakref clears when the frame dies")

# 2. A weak attribute holding a coroutine handle reads back the live handle.
class Holder {
    weak task
}
h = Holder()
c2 = co Seven()
h.task = c2
assert(h.task.result == 7, "weak attribute read upgrades the coroutine handle")
c2 = void
time.sleep(0.05)
k = 0
while k < 20000 {
    t = {"a": k}
    k += 1
}
assert(h.task == void, "weak attribute clears when the coroutine frame dies")

# 3. An iterator is a weak-ref target and stays consumable after the upgrade.
lst = [1, 2, 3]
it = iter(lst)
wi = weakref(it)
got = wi.get()
total = 0
for v : got {
    total += v
}
assert(total == 6, "upgraded iterator stays consumable")
got = void
it = void
assert(wi.get() == void, "iterator weakref clears when the iterator dies")

# 4. Weak containers take the new kinds on their weak sides.
c3 = co Seven()
wv = WeakValueDict()
wv.put("co", c3)
assert(wv.get("co").result == 7, "weak value dict resolves a live coroutine handle")
c3 = void
time.sleep(0.05)
k = 0
while k < 20000 {
    t = {"a": k}
    k += 1
}
assert(wv.get("co") == void, "weak value dict entry clears with the coroutine")

it2 = iter([4, 5])
ws = WeakSet()
ws.add(it2)
assert(ws.has(it2), "weak set holds a live iterator")
it2 = void
assert(ws.empty(), "weak set entry with a dead iterator prunes on access")

# 5. Heap strings on the weak sides (interned strings are immortal and never
# enter the registry; the heap forms below die like objects).
sk = "heap-key-" + str(777)
wd = WeakDict()
wd.put(sk, 42)
assert(wd.get(sk) == 42, "weak dict with a heap-string key resolves")
sk = void
assert(wd.empty(), "weak dict entry with a dead string key prunes on access")

sv = "heap-value-" + str(888)
wv2 = WeakValueDict()
wv2.put("k", sv)
assert(wv2.get("k") == "heap-value-888", "weak value dict resolves a live heap string")
sv = void
assert(wv2.get("k") == void, "weak value dict string entry clears with the string")

sk2 = "heap-wk-" + str(999)
wk = WeakKeyDict()
wk.put(sk2, "payload")
assert(wk.get(sk2) == "payload", "weak key dict with a heap-string key resolves")
sk2 = void
assert(wk.empty(), "weak key dict entry with a dead string key prunes on access")

# 6. Callable values are weak targets now (the callable side of the
# registry); slots without attachable storage stay rejected.
function TargetFn() {
    return 1
}
wf = weakref(TargetFn)
assert(wf.get() != void, "function targets resolve through the callable registry")
thrown = false
try {
    wi2 = weakref(42)
} catch e {
    thrown = true
}
assert(thrown, "scalar targets stay rejected (nothing to attach to)")

print("PASS gc/weakref-coro-iter\n")
