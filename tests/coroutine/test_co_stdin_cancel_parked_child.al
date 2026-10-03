#!al
# Helper child process for test_co_stdin_cancel_parked.al.
#
# Runs with a live but empty pipe on stdin so readLine parks on the stdin
# registry. Cancels one parked reader (the cancelled frame's registry entry
# must be erased), drops its handle so the DONE frame is reclaimed, parks
# four fresh readers that reuse the freed slab slots, then feeds four
# lines: every line must reach exactly one live reader - the stale entry
# must not consume or corrupt a wake, and the freed frame must not be
# woken.

import sys
import time

if sys.argv.len < 2 {
    <: "SKIP: helper child, run via test_co_stdin_cancel_parked.al\n"
    exit(0)
}

function Reader() {
    v = readLine()
    return v
}

# Part 1: cancel a parked stdin reader.
r = co Reader()
spins = 0
while r.state != "waiting" && spins < 500000 {
    spins = spins + 1
}
assert(r.state == "waiting", "reader must park on the empty pipe")

r.cancel()
try {
    r.result
    assert(false, "cancelled reader must fault")
} catch e {
    assert(type(e).name == "CancelledError", "cancel class: " + type(e).name)
}
assert(r.state == "done", "cancelled reader finished")

# Drop the handle so the DONE frame can be reclaimed, then let the cancel
# bookkeeping settle before reusing its slab slot.
r = 1
time.sleep(0.05)

# Part 2: fresh readers park (reusing freed frame slots), then every fed
# line must reach exactly one of them.
churn = []
i = 0
while i < 4 {
    churn.append(co Reader())
    i = i + 1
}
i = 0
while i < 4 {
    spins = 0
    while churn[i].state != "waiting" && spins < 500000 {
        spins = spins + 1
    }
    assert(churn[i].state == "waiting", "churn reader " + str(i) + " parked")
    i = i + 1
}

i = 0
while i < 4 {
    feedInput("line-" + str(i) + "\n")
    i = i + 1
}

got = []
i = 0
while i < 4 {
    v = churn[i].wait(5000)
    got.append(v)
    i = i + 1
}

i = 0
while i < 4 {
    want = "line-" + str(i) + "\n"
    seen = 0
    j = 0
    while j < got.len {
        if got[j] == want {
            seen = seen + 1
        }
        j = j + 1
    }
    assert(seen == 1, "line-" + str(i) + " delivered exactly once (seen " + str(seen) + ")")
    i = i + 1
}

<: "PASS: stdin cancel registry clean\n"
