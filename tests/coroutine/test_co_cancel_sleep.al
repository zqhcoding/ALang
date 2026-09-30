import time

# cancel during in-flight blocking I/O (sleep): the CancelledError must be
# injected at the parked operation's re-dispatch, not after it completes.
function Sleeper() {
    try {
        time.sleep(10)
        return "finished"
    } catch e {
        return "cancelled-in-coroutine"
    }
}
c = co Sleeper()
time.sleep(0.05)
ok = c.cancel()
assert(ok == true, "cancel on waiting coro")
r = c.wait(5000)
assert(r == "cancelled-in-coroutine", "sleep-cancel result: " + str(r))
assert(c.cancel() == false, "done coro cancel")
<: "PASS sleep-cancel"
