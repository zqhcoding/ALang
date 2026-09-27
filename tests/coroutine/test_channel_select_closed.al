# channelSelect on closed channels: a recv case on a closed+empty channel
# and a send case on a closed channel must throw ChannelClosedError at the
# scan (SPEC 13.11/13.12) - including the unbuffered send case, which used
# to park until timeout because readiness was cap-dependent. Also pins
# timeout=0 and multi-ready ordering.
import time

# --- Closed recv case throws at the scan ---
chClosed = channel()
chClosed.close()
try {
    channelSelect([[chClosed, "recv"]], 100)
    assert(false, "recv on closed must throw")
} catch e {
    assert(type(e).name == "ChannelClosedError", "recv-on-closed threw: " + type(e).name)
}

# --- Closed send case throws at the scan, regardless of buffering ---
try {
    channelSelect([[chClosed, "send", 1]], 100)
    assert(false, "send on closed (unbuffered) must throw")
} catch e {
    assert(type(e).name == "ChannelClosedError", "send-on-closed threw: " + type(e).name)
}
chClosedBuf = channel(2)
chClosedBuf.close()
try {
    channelSelect([[chClosedBuf, "send", 1]], 100)
    assert(false, "send on closed (buffered, space) must throw")
} catch e {
    assert(type(e).name == "ChannelClosedError", "send-on-closed-buffered threw: " + type(e).name)
}

# --- Multiple ready cases: first in registration order wins ---
ch1 = channel(1)
ch2 = channel(1)
ch1.send("one")
ch2.send("two")
r = channelSelect([[ch1, "recv"], [ch2, "recv"]], 1000)
assert(r[0] == 0 && r[1] == "one", "first-ready order, got: " + str(r))
# The losing case stays queued.
r2 = channelSelect([[ch2, "recv"]], 1000)
assert(r2[0] == 0 && r2[1] == "two", "remaining case, got: " + str(r2))

# --- Deadline already expired at entry: immediate timeout return ---
ch3 = channel()
t0 = time.monotonic()
r3 = channelSelect([[ch3, "recv"]], 0)
elapsed = time.monotonic() - t0
assert(r3[0] == -1, "expired deadline must time out, got: " + str(r3))
assert(elapsed < 0.5, "expired deadline must not park for long: " + str(elapsed))

<: "PASS channelSelect closed cases + ordering + expired deadline"
