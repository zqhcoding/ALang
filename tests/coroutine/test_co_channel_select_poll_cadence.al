# Reproduction: a ticker coroutine parking in a bounded channelSelect wakes
# at the select's poll cadence (kSelectPollMs = 5ms), not at its own timeout
# (50ms) - select rendezvous participation is not implemented, so the poll
# timer is the only wake source, and the ticker posts one tick per wake.
# A downstream frame loop consuming those ticks then spins at the poll
# cadence (the downstream TUI idle burn: ~240 full RunOnce cycles/s).
#
# Asserts the tick rate over a 1s window: the 50ms timeout allows ~20
# ticks; the 5ms poll cadence produces ~200. The margin sits well between.

import time

wakeCh = channel()
bus = channel(64)

ticker = co {
    while true {
        channelSelect([[wakeCh, "recv"]], 50)
        bus.send("tick")
    }
}

processed = 0
deadline = time.monotonicMs() + 1000
while time.monotonicMs() < deadline {
    ev = bus.recv()
    processed += 1
}

<: "ticks/s=" + str(processed) + "\n"
assert(processed <= 60,
       %"select poll cadence: {processed} ticks in 1s (expected ~20 at the 50ms timeout)")
