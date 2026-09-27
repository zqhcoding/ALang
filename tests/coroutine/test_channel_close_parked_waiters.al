# Channel close with parked senders: SPEC 13.12 - a parked send() wakes with
# ChannelClosedError and its value is NOT silently dropped. Also covers close
# idempotency and drain-after-close for parked receivers (a parked receiver
# wakes into the fresh logic which drains remaining buffered values before
# any close error).
import time

# --- Part 1: close with a parked sender must throw into the sender ---
ch = channel()

function Sender() {
    ch.send(42)
    return "sent"
}

s = co Sender()
time.sleep(0.05)
assert(s.state == "waiting", "sender parked before close")
ch.close()
ch.close()  # idempotent
try {
    v = s.wait(2000)
    assert(false, "parked send must not succeed on close (got: " + str(v) + ")")
} catch e {
    assert(type(e).name == "ChannelClosedError", "parked sender woke with: " + type(e).name)
}

# --- Part 2: close with a parked receiver and buffered items: drain first ---
ch2 = channel(4)
ch2.send(1)
ch2.send(2)

function RecvOne(c) {
    return c.recv()
}

r = co RecvOne(ch2)
time.sleep(0.05)
ch2.close()
v = r.wait(2000)
assert(v == 1, "parked receiver must drain buffered value, got: " + str(v))
assert(ch2.recv() == 2, "post-close recv drains the rest of the buffer")
try {
    ch2.recv()
    assert(false, "recv on closed+empty must throw")
} catch e {
    assert(type(e).name == "ChannelClosedError", "closed+empty recv threw: " + type(e).name)
}
assert(ch2.closed == true, "closed attribute")
assert(ch2.len == 0, "len after drain")

<: "PASS channel close vs parked waiters"
