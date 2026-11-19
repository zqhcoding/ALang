import time

# atomic: RMW under concurrent coros (the counter race under sequential coroutines)
counter = atomic(0)
function Bump(n) {
    for i : range(n) {
        counter.add(1)
    }
    return counter.get()
}
c1 = co Bump(1000)
c2 = co Bump(1000)
c1.wait(5000)
c2.wait(5000)
assert(counter.get() == 2000, "atomic counter: " + str(counter.get()))

# cas/swap
a = atomic(5)
assert(a.cas(5, 7) == true, "cas success")
assert(a.cas(5, 9) == false, "cas failure")
assert(a.swap(10) == 7, "swap old")
assert(a.get() == 10, "get after swap")

# mutex: check-then-act across yields
mux = mutex()
balance = atomic(0)
function Depositor(n) {
    for i : range(n) {
        mux.lock()
        balance.add(1)
        mux.unlock()
    }
}
d1 = co Depositor(50)
d2 = co Depositor(50)
d1.wait(5000)
d2.wait(5000)
<: "balance=" + str(balance.get())
assert(balance.get() == 100, "mutex balance: " + str(balance.get()))
assert(mux.tryLock() == true, "unlocked at end")
mux.unlock()

# coScope: structured join + fail-fast
sc = coScope()
function Work() {
    time.sleep(10)
    return "never"
}
function Quick() {
    return 7
}
h = sc.run(Quick)
r = sc.wait(5000)
assert(r.len == 1 && r[0] == 7, "scope result: " + str(r))
assert(h.done, "child done after wait")

# fail-fast: a faulting child cancels the spawner's siblings
function Faulty() {
    time.sleep(20)
    panic("scope boom")
}
sc2 = coScope()
sc2.run(Faulty)
caught = false
try {
    sc2.wait(5000)
} catch e {
    caught = true
}
assert(caught, "scope fail-fast rethrows")
