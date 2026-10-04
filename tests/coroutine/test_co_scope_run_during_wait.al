# Regression: coScope.wait() held ScopeData::mu across the whole join (the
# per-child drive loops included), so a child calling sc.run() during the
# wait blocked acquiring the scope mutex while the waiter held it - a
# certain deadlock on the single-worker runtime and a timing-dependent one
# under M:N. Dynamic work addition during a join must stay legal (the same
# property waitGroup add() already guarantees, SPEC 13.10); the scope lock
# must only cover registration and child-list reads.

import time

sc = coScope()

function LateAdder() {
    # Runs while the parent is inside sc.wait(): registering a new child
    # into the same scope must not deadlock against the join.
    sc.run(function() {
        time.sleep(0.05)
        return "late"
    })
    return "adder"
}

sc.run(LateAdder)
sc.run(function() {
    time.sleep(0.05)
    return "early"
})

res = sc.wait(3000)
assert(res.len == 3, "join collected every child: " + str(res.len))
foundAdder = false
foundEarly = false
foundLate = false
i = 0
while i < res.len {
    if res[i] == "adder" {
        foundAdder = true
    }
    if res[i] == "early" {
        foundEarly = true
    }
    if res[i] == "late" {
        foundLate = true
    }
    i = i + 1
}
assert(foundAdder && foundEarly && foundLate, "all three child results present (adder=" + str(foundAdder) +
      ", early=" + str(foundEarly) + ", late=" + str(foundLate) + ")")

<: "PASS test_co_scope_run_during_wait"
