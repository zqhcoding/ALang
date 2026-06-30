# Test: time.sleep basic (coroutine sleep)
import time
function sleeper() {
    time.sleep(100)
    <: "woke up"
}
co sleeper()