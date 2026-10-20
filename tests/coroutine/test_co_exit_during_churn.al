#!al
# Exit-during-churn guard: worker coros keep allocating/churning while the
# main coroutine calls exit(0) mid-flight. The shutdown must stop and join
# the M:N workers BEFORE ReleaseAll frees the heap - a worker still running
# a slice touches objects the teardown is freeing (the exit-time
# dead-object unref family). Expected: the process exits cleanly (rc 0)
# with "EXIT-OK" printed; under ASan a UAF aborts instead.

import time

wg = waitGroup()
wg.add(2)

function churner(id) {
    extern wg
    n = 0
    while true {
        junk = []
        j = 0
        while j < 64 {
            junk.append([j, %"churn-{id}-{n}-{j}"])
            j += 1
        }
        n += 1
    }
}

i = 0
while i < 2 {
    co churner(i)
    i += 1
}

time.sleep(0.05)
print("EXIT-OK")
exit(0)
