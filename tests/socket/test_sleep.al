# Test: time.sleep basic (coroutine sleep)
import time
function Sleeper() {
    time.sleep(0.1)
    <: "woke up"
}
co Sleeper()