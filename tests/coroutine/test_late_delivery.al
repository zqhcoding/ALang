import time

# Issue 1 red test: a coroutine parked on sleep whose completion fires while
# nobody pumps must still be delivered when a later wait observes it.
function Mk(v, sec) {
    time.sleep(sec)
    return v
}

slow = co Mk(9, 0.2)
try {
    waitAll([slow], 10)
    assert(false, "expected timeout")
} catch e {
    assert(type(e).name == "TimeoutError", "timeout class")
}
assert(slow.state != "done", "still waiting")

# wait on slow AFTER its completion fired (200ms) while nobody pumped:
r = slow.wait(10000)
assert(r == 9, "late delivery: " + str(r))
<: "PASS late-delivery"
