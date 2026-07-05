# Test: coroutine yield/resume via time.sleep
import time
function Sleeper() {
    time.sleep(10)
}
c = co Sleeper()
<: c.result
