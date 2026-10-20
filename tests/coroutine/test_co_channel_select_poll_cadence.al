# The ticker parks in a bounded channelSelect; with rendezvous registration
# the 50ms timeout arms one timer at the true remaining time (the poll
# cadence is gone), so the ticker posts one tick per timeout. A downstream
# frame loop consuming those ticks then runs at the timeout cadence.
#
# Asserts the tick rate over a 1s window: the 50ms timeout allows ~20
# ticks; a 5ms poll cadence would produce ~200. The margin sits well
# between.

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
