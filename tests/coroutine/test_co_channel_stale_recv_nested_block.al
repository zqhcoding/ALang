# Regression (stale park registration, rendezvous recv form): a recv parked
# inside a nested native callback registered its waiter entry, CoroBlock
# refused, and the entry stayed. The later sender's value was handed to that
# stale entry (consumed, pinned, wake rejected) - the real receiver that
# parked afterwards starved forever, and the stale entry's re-entry consumed
# the value without the victim ever wanting it. The refused park must
# unwind its registration so the rendezvous stays intact.

import time

ch = channel(0)
arr = [1]

# Sender: delivers at ~0.2s.
sender = co function() {
    time.sleep(0.2)
    ch.send(42)
    return "sent"
}

# The victim parks in a rendezvous recv inside the nested native callback:
# the entry is pushed, CoroBlock refuses, and the catch swallows the clear
# nested-yield error. EXACTLY ONE recv - a second callback element would
# legitimately consume the sender's rendezvous. The callback then spins
# past the sender's arrival: the stolen handoff only happens while the
# victim is ALIVE (its death sweep would clean the stale entry).
victim = co function() {
    r = arr.map(function(x) {
        try {
            ch.recv()
        } catch e {
            # expected: the clear nested-yield RuntimeError
        }
        t0 = time.timeMs()
        while time.timeMs() - t0 < 300 {
        }
        return x
    })
    return "victim-done"
}

time.sleep(0.4)

# The real receiver: red = TimeoutError (the stale entry consumed the
# sender's rendezvous).
receiver = co function() {
    v = ch.recv()
    return "got:" + str(v)
}
r = receiver.wait(2000)
assert(r == "got:42", "real receiver must get the sender's value (got " + str(r) + ")")

assert(sender.wait(2000) == "sent", "sender completed")

<: "PASS test_co_channel_stale_recv_nested_block"
