# Test: coroutine yield/resume via time.sleep
import time
function Sleeper() {
    time.sleep(0.01)
}
c = co Sleeper()
<: c.result
