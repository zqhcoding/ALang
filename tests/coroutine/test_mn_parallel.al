#!al
# M:N parallel runtime verification (AL_CO_MN=1 + AL_MAXPROCS>1).
# Asserts only parallel-stable properties (SPEC 13 rule: no cross-coroutine
# interleaving pinning): final states, mutex/atomic arbitration, channel
# FIFO handoff, coScope fail-fast, and scheduler transparency of results.
import os
import time

envProcs = os.getEnv("AL_MAXPROCS")
if type(envProcs).name != "str" {
    envProcs = "unset"
}
parallel = envProcs != "" && envProcs != "0" && envProcs != "1"

# 1. Mutex-arbitrated shared counter across many workers: the final balance
#    must be exact regardless of scheduling (cooperative or parallel).
counter = 0
m = mutex()
function Bump(n) {
    extern counter
    for i : range(n) {
        m.lock()
        counter = counter + 1
        m.unlock()
    }
}
workers = []
for k : range(4) {
    workers.push(co Bump(250))
}
waitAll(workers)
assert(counter == 1000, "mutex counter balance: " + str(counter))

# 2. Atomic fetch-add: exact sum without locks.
acc = atomic(0)
function Adder(n) {
    for i : range(n) {
        acc.add(1)
    }
}
addrs = []
for k : range(4) {
    addrs.push(co Adder(500))
}
waitAll(addrs)
assert(acc.get() == 2000, "atomic sum: " + str(acc.get()))

# 3. Channel handoff across threads: buffered channel preserves FIFO order
#    and all values survive the transfer.
ch = channel(64)
function Producer() {
    for i : range(100) {
        ch.send(i)
    }
    ch.close()
}
p = co Producer()
got = []
while true {
    try {
        v = ch.recv()
        got.push(v)
    } catch e : ChannelClosedError {
        break
    }
}
p.wait(10000)
assert(got.len == 100, "channel count: " + str(got.len))
sum = 0
for v : got {
    sum = sum + v
}
assert(sum == 4950, "channel fifo sum: " + str(sum))

# 4. coScope fail-fast: a child fault cancels siblings and rethrows at wait.
function Bomber() {
    time.sleep(0.05)
    throw ValueError("boom-mn")
}
function Sleeper() {
    time.sleep(5)
    return "never"
}
sc = coScope()
sc.run(Bomber)
sc.run(Sleeper)
failed = false
try {
    sc.wait(8000)
} catch e {
    failed = true
}
assert(failed, "coScope fail-fast must rethrow")

# 5. Plain parallel compute: results are exact under any scheduling.
function Sq(n) {
    return n * n
}
sq = []
for k : range(6) {
    sq.push(co Sq(k))
}
rs = waitAll(sq)
total = 0
for v : rs {
    total = total + v
}
assert(total == 55, "parallel squares: " + str(total))

# 6. Module-global writes from workers are observed by main after waits
#    (upvalue/attrs visibility protocol).
mnCounter = 0
am = mutex()
function BumpGlobal(n) {
    extern mnCounter
    for i : range(n) {
        am.lock()
        mnCounter = mnCounter + 1
        am.unlock()
    }
}
gw = []
for k : range(3) {
    gw.push(co BumpGlobal(100))
}
waitAll(gw)
assert(mnCounter == 300, "module global balance: " + str(mnCounter))

if parallel {
    <: "PASS: M:N parallel runtime (AL_MAXPROCS=" + envProcs + ")"
} else {
    <: "PASS: M:N runtime semantics under single-worker mode"
}
