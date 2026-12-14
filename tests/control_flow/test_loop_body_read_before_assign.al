#!al
# A4: a module-level loop body that creates a binding gets that binding reset
# between iterations. The first-iteration read before the in-iteration
# assignment reports the undefined name; a read after the in-iteration
# assignment sees the current iteration's value, and iteration 1's read
# before its own assignment reports the name again (no stale value leaks
# across the iteration boundary).
i = 0
errCount = 0
lastSeen = void
while i < 3 {
    try {
        lastSeen = x
    } catch e {
        errCount += 1
    }
    x = i * 100
    assert(x == i * 100, "read after the in-iteration assignment")
    i = i + 1
}
assert(errCount == 3, "every iteration's read before its own assignment reports the name, got " + str(errCount))
assert(lastSeen == void, "the caught reads never produced a value")

<: "PASS loop body read before assign"
