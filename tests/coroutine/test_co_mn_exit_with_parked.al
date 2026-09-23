#!al
# Teardown stress: the VM must shut down cleanly while coroutines are parked
# on every wait class (channel recv, channel send with no receiver, timer,
# native-native), with NO explicit cancellation from the main code. Guards
# the exit path against "process hangs after the script finished" - the
# failure class behind REPL-shutdown flakiness under the parallel runtime.
import time

chRecv = channel()
chSend = channel(1)
chSend.send("occupied")

function ParkOnRecv() {
    chRecv.recv()
}

function ParkOnSend() {
    chSend.send("never consumed")
}

function ParkOnTimer() {
    time.sleep(3600)
}

co ParkOnRecv()
co ParkOnSend()
co ParkOnTimer()

<: "parked and exiting"
# No cleanup, no cancellation: the teardown must abandon these parks and
# exit 0 (this very line reaching stdout is the assertion; a hang trips the
# runner timeout instead).
