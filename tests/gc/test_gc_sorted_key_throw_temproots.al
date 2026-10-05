# Regression: sorted(list, key=fn) registered each key result as a GC
# temp root, but released them only on the happy path - a key function
# that throws mid-loop leaked the registrations. The leaked entries point
# at objects whose refcount then drops to zero (freed via the refcount
# path), and the next collection traces the stale temp-root entries into
# freed memory (heap corruption / SIGSEGV). The release must run on the
# throw path too.
#
# The .env sidecar pins AL_GC_THRESHOLD=1 so every allocation collects.

function KeyOk(v) {
    return v.n
}

function KeyThrows(v) {
    if v.n == 40 {
        throw ValueError("key boom")
    }
    return v.n
}

function MakeItem(n) {
    it = Item()
    it.n = n
    return it
}

class Item {
    n = 0
}

# Build a list of instances (object payloads make the leaked temp roots
# refcount-tracked instances, so their later free leaves dangling entries).
xs = []
i = 0
while i < 80 {
    xs.append(MakeItem(i))
    i += 1
}

# A throwing key mid-loop must surface the ValueError catchably...
sawClass = "none"
try {
    r = sorted(xs, KeyThrows)
    assert(false, "sorted with throwing key must rethrow")
} catch e {
    sawClass = type(e).name
}
assert(sawClass == "ValueError", "key fault class: " + sawClass)

# ...and the temp roots must be released: drop the instances and force
# many collections (threshold=1 pins a collection per allocation). A
# leaked registration dangles once the last instance refcount drops and
# the collector traces freed memory.
xs = void
j = 0
while j < 400 {
    churn = MakeItem(j)
    j += 1
}

# The machinery still works afterwards.
ys = []
k = 0
while k < 10 {
    ys.append(MakeItem(100 - k))
    k += 1
}
r = sorted(ys, KeyOk)
assert(r[0].n == 91, "post-fault sorted first element (got " + str(r[0].n) + ")")
assert(r[9].n == 100, "post-fault sorted last element (got " + str(r[9].n) + ")")

<: "PASS test_gc_sorted_key_throw_temproots"
