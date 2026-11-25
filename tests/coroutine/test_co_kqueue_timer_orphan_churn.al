#!al
# Workload fixture for test_co_kqueue_timer_orphan.al: high-rate one-shot
# timer churn on the kqueue event loop. Poller coroutines park in
# channelSelect with a 1ms deadline while paced senders wake them, so a peer
# handoff and the deadline fire repeatedly land in the same kevent batch.
# The pump dispatches the wakeup first; the resumed select tears its timer
# down on a worker thread; the pump then harvests the already-queued one-shot
# timer event whose entry is gone. The defect form is an ERROR line on
# stderr:
#   EVFILT_TIMER ident=N has no TimerEntry: one-shot wakeup LOST
# while every message is in fact accounted: the recv totals plus the final
# buffer drain must match the sender totals exactly (no wakeup is lost; the
# diagnostic misclassifies a legitimate cancel-versus-delivery race).
#
# The process must run to completion: counters printed, DONE emitted, exit
# code 0 (the ERROR lines go to stderr, merged into stdout by the parent).

import time

windowMs = 8000
endMs = time.monotonicMs() + windowMs

function Poller(ch) {
    recv = 0
    tos = 0
    while time.monotonicMs() < endMs {
        r = channelSelect([[ch, "recv"]], 1)
        if r[0] == 0 {
            recv += 1
        } else {
            tos += 1
        }
    }
    return [recv, tos]
}

function PacedSender(ch) {
    sent = 0
    while time.monotonicMs() < endMs {
        ch.send(sent)
        sent += 1
        if sent % 2 == 0 {
            time.sleep(0.001)
        }
    }
    return sent
}

a = channel(64)
b = channel(64)
c = channel(64)

p1 = co Poller(a)
p2 = co Poller(b)
p3 = co Poller(c)
s1 = co PacedSender(a)
s2 = co PacedSender(b)
s3 = co PacedSender(c)
s4 = co PacedSender(a)
s5 = co PacedSender(c)

r1 = p1.wait(30000)
r2 = p2.wait(30000)
r3 = p3.wait(30000)
n1 = s1.wait(30000)
n2 = s2.wait(30000)
n3 = s3.wait(30000)
n4 = s4.wait(30000)
n5 = s5.wait(30000)

# Window-boundary residue: the last paced sends can land in the FIFO buffers
# right as the pollers stop counting. Drain once every sender is done so the
# accounting invariant covers each value exactly once: recv + drained == sent.
leftover = 0
while a.len > 0 {
    v = a.tryRecv()
    if !v[1] { break }
    leftover += 1
}
while b.len > 0 {
    v = b.tryRecv()
    if !v[1] { break }
    leftover += 1
}
while c.len > 0 {
    v = c.tryRecv()
    if !v[1] { break }
    leftover += 1
}

recvTotal = r1[0] + r2[0] + r3[0]
sentTotal = n1 + n2 + n3 + n4 + n5
println("recv=" + str(recvTotal) + " sent=" + str(sentTotal) + " tos=" +
        str(r1[1] + r2[1] + r3[1]) + " leftover=" + str(leftover))
assert(recvTotal + leftover == sentTotal, "every sent value must be accounted by a recv or the buffer drain: " +
       str(recvTotal) + " + " + str(leftover) + " != " + str(sentTotal))
<: "DONE"
