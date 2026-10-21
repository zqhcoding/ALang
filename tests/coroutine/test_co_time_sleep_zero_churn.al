# Sleep(0) delivery-chain churn: N coros park on 0ms timers in tight loops
# while the coordinator's pump re-enters (nothing else armed) - the shape
# that lost exactly one wake in the field (151 parks / 150 unblocks).
# Every park must be answered by exactly one wake; a lost delivery wedges
# the loop and the runner timeout catches it.
#
# Expected: PASS on every run; every coroutine completes its full loop
# count (a swallowed timer delivery parks a coro forever).

import time
import os

function SleepChurn(id, n) {
    i = 0
    while i < n {
        time.sleep(0)
        i += 1
    }
    return id
}

function ChurnAndSleep(n) {
    # Allocation churn between parks: GC rounds interleave with the 0ms
    # timer deliveries (grace bookkeeping on the delivery path).
    i = 0
    while i < n {
        acc = []
        j = 0
        while j < 40 {
            acc.append(%"row-{i}-{j}-xxxxxxxxxxxxxxxx")
            j += 1
        }
        _ = acc.join("|").len
        time.sleep(0)
        i += 1
    }
    return n
}

singleWorker = os.getEnv("AL_CO_MAXPROCS", "") == "1"
n = 400
if !singleWorker {
    n = 1500
}

workers = []
k = 0
while k < 4 {
    workers.append(co SleepChurn(k, n))
    k += 1
}
churner = co ChurnAndSleep(n)

for w : workers {
    r = w.wait(60000)
    if r == void {
        assert(false, "sleep churn coroutine timed out")
    }
}
r = churner.wait(60000)
if r == void {
    assert(false, "churn coroutine timed out")
}
<: "PASS sleep(0) delivery churn"
