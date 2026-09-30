import time

# cancel while parked on channel recv
ch = channel(1)
function Waiter(ch) {
    try {
        v = ch.recv()
        return "got " + str(v)
    } catch e {
        return "cancelled-recv"
    }
}
c = co Waiter(ch)
time.sleep(0.05)
c.cancel()
r = c.wait(5000)
assert(r == "cancelled-recv", "recv-cancel: " + str(r))
# the channel is still usable after the waiter was cancelled
ch.send(5)
r2 = ch.tryRecv()
assert(r2[1] == true && r2[0] == 5, "channel usable after cancel: " + str(r2))
<: "PASS recv-cancel"
