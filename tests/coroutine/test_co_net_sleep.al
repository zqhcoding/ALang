# Test: coroutine yield/resume via time.sleep
import time
function sleeper() {
    time.sleep(10)
}
c = co sleeper()
<: c.result
