#!al
# Regression: cross-thread channel hand-off under the parallel runtime (M:N).
# A producer coroutine on a worker thread sends through a buffered channel
# while the main coroutine receives; then the roles swap with an unbuffered
# channel. Guards the channel park/wake protocol that replaced freeloop's
# informal shared-list queues.
import time

chan = channel(64)

function Producer() {
    i = 0
    while i < 100 {
        chan.send("m" + str(i))
        i = i + 1
    }
    chan.close()
}

co Producer()

received = 0
last = ""
while true {
    # A closed channel THROWS ChannelClosedError on recv (SPEC 13.12): drain
    # via try/catch, not a void sentinel.
    try {
        v = chan.recv()
    } catch e {
        break
    }
    last = v
    received = received + 1
}
if received != 100 {
    <: "FAIL: received " + str(received) + " expected 100"
    exit(1)
}
if last != "m99" {
    <: "FAIL: last message wrong: " + last
    exit(1)
}

# Unbuffered: direct rendezvous between two coroutines on different threads.
sync = channel()
ack = channel()

function Ping() {
    sync.send("ping")
    ack.recv()
}

co Ping()
got = sync.recv()
if got != "ping" {
    <: "FAIL: rendezvous message wrong: " + got
    exit(1)
}
ack.send("ack")
<: "PASS"
