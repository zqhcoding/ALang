#!al
# Regression (iterator container lifetime): CreateIterator treated List/Dict/
# Set containers as non-owning back-references kept alive by GC tracing only,
# so once the last real holder released its pin the refcount path freed the
# source while a live iterator was still mid-loop - the next advance then read
# and unref'd freed memory. Every iterator now owns its container for its
# lifetime (CreateIterator pins every kind; UnrefChildSlots / ClearChildSlots /
# Iterator::Reset release it). The .env forces a GC round on every allocation
# (AL_GC_THRESHOLD=1), so a dropped source dies immediately instead of
# surviving until an incidental sweep.

function mkList(n) {
    lst = []
    i = 0
    while i < n {
        lst.append(i * i)
        i = i + 1
    }
    return lst
}

# (a) explicit iter(): drop the last real holder right after creation; the
# iterator's own pin must keep the list readable through exhaustion.
src = mkList(6)
it = iter(src)
src = 0
total = 0
done = false
while done == false {
    try {
        total = total + next(it)
    } catch e {
        done = true
    }
}
assert(total == 55, "scenario a sum: " + str(total))

# (b) for-in over a call-result temporary: the source exists only as the loop
# operand; churn allocations cross GC rounds on every step of the walk.
sum2 = 0
for v : mkList(50) {
    sum2 = sum2 + v
    churn = [v, v + 1, {"k": v}]
}
assert(sum2 == 40425, "scenario b sum: " + str(sum2))

# (c) reassign an outer variable that also referenced the source while the
# iteration is in flight; the original list must survive to the last element.
outer = mkList(5)
it2 = iter(outer)
sum3 = 0
i = 0
while i < 5 {
    sum3 = sum3 + next(it2)
    outer = mkList(1)
    churn2 = {"step": i}
    i = i + 1
}
assert(sum3 == 30, "scenario c sum: " + str(sum3))

# Dict source: same contract for the internal Dict container; drop the holder
# before the first advance and collect every key back.
d = {"alpha": 1, "beta": 2, "gamma": 3}
dit = iter(d)
d = 0
keys = []
dkdone = false
while dkdone == false {
    try {
        keys.append(next(dit))
    } catch e {
        dkdone = true
    }
}
assert(keys.len == 3, "dict key count: " + str(keys.len))
assert(keys.contains("alpha") && keys.contains("beta") && keys.contains("gamma"),
    "dict keys corrupted: " + str(keys))

<: "PASS test_gc_iterator_container_lifetime"
