# channelSelect rendezvous participation: a parked select is woken by the
# completing peer's handoff (send handoff, recv handoff, close) or by
# cancellation - no poll timer exists. The close section hangs forever on
# the pre-rendezvous polling select (a deadline-less park had no other wake
# source), so it pins the registration itself.

import time

# 1. deadline-less recv case: the peer sends 20ms later; the select must
#    complete with the value.
ch1 = channel(0)
function LateSend(ch, v) {
    time.sleep(0.02)
    ch.send(v)
    return "sent"
}
function SelectRecv1(ch) {
    return channelSelect([[ch, "recv"]])
}
p1s = co SelectRecv1(ch1)
time.sleep(0.01)
p1 = co LateSend(ch1, 7)
r1 = p1s.wait(3000)
assert(r1.len == 2 && r1[0] == 0 && r1[1] == 7, "deadline-less recv wake: " + str(r1))
assert(p1.wait(3000) == "sent", "sender completed")

# 2. recv case completing a PARKED sender: the sender parks before the
#    select registers; the sender's rendezvous completes against the
#    select's registered entry.
ch2 = channel(0)
function BlockSend(ch, v) {
    ch.send(v)
    return "done"
}
function SelectRecv2(ch) {
    return channelSelect([[ch, "recv"]])
}
p2s = co SelectRecv2(ch2)
time.sleep(0.01)
p2 = co BlockSend(ch2, 11)
assert(p2.wait(3000) == "done", "parked sender unblocked by the select's entry")
r2 = p2s.wait(3000)
assert(r2[0] == 0 && r2[1] == 11, "recv rendezvous with parked sender: " + str(r2))

# 3. close wakes a parked deadline-less select: ChannelClosedError.
ch3 = channel(0)
function LateClose(ch) {
    time.sleep(0.02)
    ch.close()
    return "closed"
}
function SelectUntilClose(ch) {
    try {
        channelSelect([[ch, "recv"]])
        return "returned"
    } catch e {
        if (type(e).name == "ChannelClosedError") {
            return "closed-err"
        }
        return "other:" + type(e).name
    }
}
p3s = co SelectUntilClose(ch3)
time.sleep(0.01)
p3 = co LateClose(ch3)
assert(p3s.wait(3000) == "closed-err", "close wake surfaces ChannelClosedError: " + str(p3s.result))
assert(p3.wait(3000) == "closed", "closer completed")

# 4. cancel interrupts a parked deadline-less select. The caught error name
#    rides the coroutine's return value (a coroutine's module-global writes
#    are not synchronized back to main, SPEC 13.5).
ch4 = channel(0)
function ParkForever(ch) {
    try {
        channelSelect([[ch, "recv"]])
        return "returned"
    } catch e {
        return "cancelled:" + type(e).name
    }
}
p4 = co ParkForever(ch4)
time.sleep(0.02)
p4.cancel()
res4 = p4.wait(3000)
assert(res4 == "cancelled:CancelledError", "cancel interrupts a timer-less select park: " + str(res4))

<: "PASS select rendezvous wake"
