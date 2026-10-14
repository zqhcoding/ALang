# Reproduction: a coroutine parked in a deadline-less channelSelect is
# polled every kSelectPollMs (5ms) by its own poll timer - the wake count
# over a quiet window exposes the spin (rendezvous participation is not
# implemented, so the poll is the only wake source). With select
# rendezvous the parked select registers on the channel's waiter list and
# sleeps until the sender's handoff: zero poll resumes in the quiet
# window, exactly one wake on the send.
#
# The functional contract is unchanged either way (the value is delivered);
# the asserted observable is the wake/resume count.

import time

ch = channel(1)
state = {"resumes": 0, "got": "", "done": false}

parked = co {
    while true {
        pair = channelSelect([[ch, "recv"]])
        state["resumes"] += 1
        v = pair[1]
        if v != void && v != "" {
            state["got"] = v
            state["done"] = true
            break
        }
    }
}

# Quiet window: no producer, no deadline - the parked select must sleep.
time.sleep(0.2)
quietResumes = state["resumes"]

ch.send("payload")
time.sleep(0.1)

assert(state["done"] && state["got"] == "payload",
       %"select rendezvous: value not delivered, got={state["got"]} done={state["done"]}")
assert(quietResumes == 0,
       %"select rendezvous: {quietResumes} poll resumes in the quiet window (expected 0)")
assert(state["resumes"] <= 2,
       %"select rendezvous: {state["resumes"]} resumes total (expected <= 2: one handoff wake)")
<: "resumes=" + str(state["resumes"]) + " quiet=" + str(quietResumes) + "\n"
