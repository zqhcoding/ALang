# Test: time.sleep basic (coroutine sleep)
import time
function Sleeper() {
    time.sleep(100)
    <: "woke up"
}
co Sleeper()