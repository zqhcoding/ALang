#!al
# SPEC 13.12: buffered channel FIFO order spans parked senders. A sender
# that parks on a full buffer holds the OLDEST unconsumed value, so its
# value must be delivered before any value sent later - the receiver drains
# the buffered value first and the parked sender's value moves into the
# freed slot (strict FIFO, no starvation).
#
# cap=1: send(1) fills the buffer; send(2) parks (a receiver will see it as
# the next-in-line value); then recvs must yield 1 then 2.

results = []
done = false

function Sender(ch) {
    extern results
    ch.send(1)
    ch.send(2)
}

ch = channel(1)
p = co Sender(ch)

# Drain twice. The first recv takes buffered 1 (and transfers parked 2 into
# the freed slot, waking the sender); the second recv takes 2.
first = ch.recv()
second = ch.recv()
p.wait(5000)

assert(first == 1, "first=" + str(first))
assert(second == 2, "second=" + str(second))
<: "PASS: §13.12 FIFO across parked senders"
