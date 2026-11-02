# SPEC 14.13 mutex/atomic: atomic RMW under concurrency; mutex critical
# sections with FIFO ownership transfer.
import time

counter = atomic(0)
function Bump(n) {
  for i : range(n) {
    counter.add(1)
  }
  return counter.get()
}
c1 = co Bump(500)
c2 = co Bump(500)
c1.wait(5000)
c2.wait(5000)
assert(counter.get() == 1000, "atomic counter: " + str(counter.get()))

a = atomic(5)
assert(a.cas(5, 7) == true, "cas success")
assert(a.cas(5, 9) == false, "cas failure")
assert(a.swap(10) == 7, "swap returns old")
assert(a.get() == 10, "get")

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
assert(balance.get() == 100, "balance: " + str(balance.get()))
assert(mux.tryLock(), "unlocked at end")
mux.unlock()
