#!al
# GC safety of sorted(key=...) under a CROSS-THREAD safepoint collection.
#
# sorted() holds its freshly built result list only as a C++ local protected
# by a GC temp root while the user key callback runs (CallFunctionAndReturn
# drives the callback through the nested dispatch loop, whose cadence gate is
# a safepoint arrival point). A pending GC round parks the MAIN executor
# mid-callback; the barrier collection may then be claimed by a worker
# executor. The collector must see the parked thread's temp-root registration
# - with a thread_local registry the in-progress result list looked
# unreachable to the collecting thread and was swept under its owner
# (use-after-poison inside IntrSeq, reported by a downstream FA session).
#
# Churn coroutines keep GC barrier requests perpetually pending and
# AL_GC_THRESHOLD=1 (see the .env) makes nearly every allocation window
# request a round, so the main frame parks mid-key-callback constantly.

function KeyOf(e) {
    # Allocates on every call: the nested callback keeps re-entering the
    # safepoint cadence gate and keeps the GC request pressure on.
    tmp = [e.n, e.n * 3, %"k{e.n}"]
    return tmp[1] - e.n
}

function Churn(rounds, tag) {
    acc = 0
    for i : range(rounds) {
        d = {"tag": tag, "i": i, "pad": %"pad-{i}-{tag}"}
        lst = [d, d, d]
        acc = acc + lst.len
        if i % 4 == 0 {
            yield
        }
    }
    return acc
}

function MakeElements(count) {
    elems = []
    seed = 123456789
    for i : range(count) {
        seed = (seed * 1103515245 + 12345) % 2147483648
        elems.append({"n": seed % 10000, "idx": i})
    }
    return elems
}

COUNT = 240
ROUNDS = 40

data = MakeElements(COUNT)

origSum = 0
for e : data {
    origSum = origSum + e.n
}
assert(origSum > 0, "fixture should contain nonzero keys")

ch1 = co Churn(3000, "a")
ch2 = co Churn(3000, "b")
ch3 = co Churn(2400, "c")

for round : range(ROUNDS) {
    result = sorted(data, KeyOf)
    assert(result.len == COUNT, %"round {round}: result length changed")
    prev = -1
    sumKeys = 0
    for e : result {
        k = e.n
        assert(k >= prev, %"round {round}: order violated at {k}")
        prev = k
        sumKeys = sumKeys + k
    }
    assert(sumKeys == origSum, %"round {round}: multiset corrupted")
}

# Join the churn coroutines so the whole workload completes under pressure.
r1 = ch1.result
r2 = ch2.result
r3 = ch3.result
assert(r1 == 9000 && r2 == 9000 && r3 == 7200, %"churn results corrupted: {r1} {r2} {r3}")

<: "PASS: sorted(key=...) survives cross-thread GC collection\n"
exit(0)
