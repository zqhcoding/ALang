# mutex / atomic contract pins (SPEC 13.13.1 / 13.13.2): ownership errors,
# tryLock, FIFO transfer with pinned arrival order, dead-owner reclamation,
# atomic op semantics + validation + contention exactness.
# Excluded here (known defect, see reviews/issues/): contended lock() from
# the main coroutine deadlocks instead of raising RuntimeError (SPEC
# 13.13.1) because the would-block guards test a never-null self pointer.
import time

# --- mutex ownership errors ---
m0 = mutex()
try {
    m0.unlock()
    assert(false, "unlock of unlocked mutex must throw")
} catch e {
    assert(type(e).name == "RuntimeError", "unlock unlocked: " + type(e).name)
}
assert(m0.tryLock() == true, "tryLock free")
assert(m0.tryLock() == false, "tryLock held")
m0.unlock()

# unlock by non-owner (a coroutine holds it)
mh = mutex()
function Holder(mm) {
    mm.lock()
    time.sleep(0.02)
    mm.unlock()
    return "held"
}
h = co Holder(mh)
time.sleep(0.005)
try {
    mh.unlock()
    assert(false, "non-owner unlock must throw")
} catch e {
    assert(type(e).name == "RuntimeError", "non-owner unlock: " + type(e).name)
}
assert(h.wait(3000) == "held", "holder finished")

# FIFO transfer with pinned arrival order: each waiter announces readiness on
# its own unbuffered channel (rendezvous), then parks on lock(); the main
# coroutine polls the waiter's state to "waiting" before releasing the next
# announcement, so lock registration order equals wake order (D7-conformant)
mf = mutex()
mf.lock()
seq = []
ann1 = channel(0)
ann2 = channel(0)
ann3 = channel(0)
function OrderedWaiter(n, ann) {
    extern seq
    ann.send(n)
    mf.lock()
    seq.append(n)
    mf.unlock()
    return n
}
w1 = co OrderedWaiter(1, ann1)
w2 = co OrderedWaiter(2, ann2)
w3 = co OrderedWaiter(3, ann3)
ann1.recv()
spins = 0
while w1.state != "waiting" && spins < 500 {
    yield
    spins = spins + 1
}
ann2.recv()
while w2.state != "waiting" && spins < 1000 {
    yield
    spins = spins + 1
}
ann3.recv()
while w3.state != "waiting" && spins < 1500 {
    yield
    spins = spins + 1
}
assert(w1.state == "waiting" && w2.state == "waiting" && w3.state == "waiting", "all waiters parked")
mf.unlock()
waitAll([w1, w2, w3])
assert(seq.len == 3, "all waiters ran")
assert(seq[0] == 1 && seq[1] == 2 && seq[2] == 3, "FIFO wake order: " + str(seq[0]) + str(seq[1]) + str(seq[2]))

# dead-owner reclamation: owner faults while holding, lock becomes usable.
# The .result drives the coroutine to its fault; the observed class is the
# unified RuntimeError wrap since the fault delivery unification (see
# reviews/issues/).
function DeadOwner(mx) {
    mx.lock()
    throw Exception("owner dies holding the lock")
}
function LaterLock(mx) {
    returnFlag = false
    mx.lock()
    returnFlag = true
    mx.unlock()
    return "locked-later"
}
# dead-owner reclamation: owner faults while holding, lock becomes usable.
# The .result drives the coroutine to its fault; the observed class is the
# unified RuntimeError wrap since the fault delivery unification (see
# reviews/issues/).
md = mutex()
dc = co DeadOwner(md)
try {
    dc.result
    assert(false, "owner fault must propagate")
} catch e {
    assert(type(e).name == "RuntimeError", "owner fault observed: " + type(e).name)
}
lc = co LaterLock(md)
assert(lc.wait(3000) == "locked-later", "lock reclaimed after owner death")

# mutex actually excludes: concurrent counter without atomic stays consistent
mp = mutex()
balance = {"v": 0}
function Deposit(mx, acc, n) {
    for i : range(n) {
        mx.lock()
        acc["v"] = acc["v"] + 1
        mx.unlock()
        yield
    }
    return n
}
ds = []
for i : range(4) {
    ds.append(co Deposit(mp, balance, 100))
}
waitAll(ds)
assert(balance["v"] == 400, "mutex-protected balance exact, got " + str(balance["v"]))

# --- atomic ---
try {
    atomic("x")
    assert(false, "non-int init must throw")
} catch e {
    assert(type(e).name == "TypeError", "atomic init: " + type(e).name)
}
at = atomic(10)
assert(at.add(5) == 10, "add returns the OLD value")
assert(at.get() == 15, "get after add")
assert(at.swap(100) == 15, "swap returns the OLD value")
assert(at.get() == 100, "get after swap")
assert(at.cas(100, 7) == true, "cas hit")
assert(at.cas(999, 8) == false, "cas miss")
assert(at.get() == 7, "get after cas")
try {
    at.set("no")
    assert(false, "set non-int must throw")
} catch e {
    assert(type(e).name == "TypeError", "set non-int: " + type(e).name)
}
try {
    at.add(1.5)
    assert(false, "add float must throw")
} catch e {
    assert(type(e).name == "TypeError", "add float: " + type(e).name)
}

# contention exactness: fetch-add under yielding concurrency is exact
acc = atomic(0)
function Bump() {
    for i : range(500) {
        acc.add(1)
        yield
    }
    return 1
}
bs = []
for i : range(8) {
    bs.append(co Bump())
}
waitAll(bs)
assert(acc.get() == 4000, "atomic contention exact, got " + str(acc.get()))

<: "PASS audit mutex atomic"
